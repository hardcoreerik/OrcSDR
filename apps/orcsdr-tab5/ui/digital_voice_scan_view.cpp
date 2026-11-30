#include "digital_voice_scan_view.hpp"
#include "digital_voice_live_common.hpp"
#include "digital_voice_dashboard_paint.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace orcsdr::digital_voice_ui {
namespace scan_layout {
Geometry geometry(Density d) {
  Geometry g{};
  const bool basic = d == Density::discovery_first;
  g.a = basic ? layout::kBasicHero : layout::kAdvancedMain;
  g.b = basic ? layout::kBasicFacts : layout::kAdvancedFacts;
  const Rect a = g.a, b = g.b;
  g.status = {a.x + 14, a.y + 46, a.w - 28, 50};
  g.freq = {a.x + 14, a.y + 100, a.w - 28, 64};
  g.mode = {a.x + 10, a.y + 6, a.w - 20, 38};
  if (basic) {
    // The controls sit right under the frequency; everything below them, down to the card edge, is the RF level strip.
    g.start = {a.x + 14, a.y + 170, 150, 44};
    g.hold = {a.x + 172, a.y + 170, 100, 44};
    g.skip = {a.x + 280, a.y + 170, 80, 44};
    g.save = {a.x + 368, a.y + 170, 90, 44};
    g.plan_prev = {a.x + 466, a.y + 170, 110, 44};      // PLAN: opens the plan picker in the right-hand card
    g.plan_next = {0, 0, 0, 0};
    g.discover = {a.x + 584, a.y + 170, 140, 44};
    g.plan = {a.x + 14, a.y + 220, a.w - 28, 26};
    g.bar = {a.x + 18, a.y + 252, a.w - 36, 16};
    g.counts = {a.x + 14, a.y + 274, a.w - 28, 32};
    g.ladder = {a.x + 14, a.y + 312, a.w - 28, 50};
    g.reason = {0, 0, 0, 0};                             // a reason a control is off is drawn over the top of the RF strip
    g.trace = {a.x + 18, a.y + 370, a.w - 36, 92};
  } else {
    g.plan = {a.x + 14, a.y + 168, a.w - 28, 30};
    g.bar = {a.x + 18, a.y + 206, a.w - 36, 16};
    g.counts = {a.x + 14, a.y + 230, a.w - 28, 34};
    g.ladder = {a.x + 14, a.y + 272, a.w - 28, 54};
    g.reason = {a.x + 14, a.y + 334, a.w - 28, 30};
    g.trace = {0, 0, 0, 0};
    g.start = {a.x + 18, a.y + 376, 170, 42};
    g.hold = {a.x + 196, a.y + 376, 122, 42};
    g.skip = {a.x + 326, a.y + 376, 98, 42};
    g.save = {a.x + 18, a.y + 426, 142, 42};
    g.plan_prev = {a.x + 168, a.y + 426, 120, 42};
    g.plan_next = {0, 0, 0, 0};
    g.discover = {a.x + 296, a.y + 426, 168, 42};
  }
  // The plan picker replaces the signal list in the right-hand card.
  g.picker = {b.x + 10, b.y + 54, b.w - 20, b.h - 54 - 30};
  const int bw = (b.w - 36 - 8) / 2;
  g.pick_done = {b.x + 18, b.y + b.h - 104, b.w - 36, 56};
  g.pick_prev = {b.x + 18, b.y + b.h - 104 - 64, bw, 56};
  g.pick_next = {b.x + 18 + bw + 8, b.y + b.h - 104 - 64, bw, 56};
  const int row_h = 50;
  for (size_t i = 0; i < kScanHits; ++i) g.row[i] = {b.x + 10, b.y + 54 + static_cast<int>(i) * (row_h + 4), b.w - 20, row_h};
  g.list_title_y = b.y + 32;
  g.detail_title_y = b.y + 54 + static_cast<int>(kScanHits) * (row_h + 4) + 14;
  g.detail = {b.x + 10, g.detail_title_y + 14, b.w - 20, b.y + b.h - 36 - (g.detail_title_y + 14)};
  g.footer_y = b.y + b.h - 18;
  return g;
}
}  // namespace scan_layout

namespace {
using namespace paint;
using scan_layout::Geometry;

enum W { w_status, w_freq, w_plan, w_bar, w_counts, w_ladder, w_reason, w_start, w_hold, w_skip, w_save, w_prev, w_next, w_discover, w_mode, w_trace,
         w_row0, w_detail = w_row0 + static_cast<int>(kScanHits), w_picker, w_count };
static_assert(w_count <= ScanView::kWidgets, "signature table too small");

struct Hash {
  uint32_t h = 2166136261u;
  void u32(uint32_t v) { for (int i = 0; i < 4; ++i) { h ^= (v >> (8 * i)) & 0xffu; h *= 16777619u; } }
  void str(const char* s) { while (s && *s) { h ^= static_cast<uint8_t>(*s++); h *= 16777619u; } h ^= 0xffu; h *= 16777619u; }
};

bool running(const Snapshot& s) {
  return s.scan.phase == ScanPhase::settling || s.scan.phase == ScanPhase::scanning || s.scan.phase == ScanPhase::holding ||
         s.scan.phase == ScanPhase::paused;
}
bool discover_first(const Snapshot& s) { return s.db_available && s.db_systems == 0 && !running(s) && !s.discover_running; }
uint16_t stage_color(ScanStage st) {
  switch (st) {
    case ScanStage::ready:return kWhite;
    case ScanStage::scanning:return kCyan;
    case ScanStage::candidate:case ScanStage::sync:return kAmber;
    case ScanStage::integrity:case ScanStage::identity:return kGreen;
    case ScanStage::hold:return kCyan;
    case ScanStage::paused:return kAmber;
    case ScanStage::error:return kRed;
    default:return kMuted;
  }
}
const char* short_evidence(Evidence e) {
  switch (e) {
    case Evidence::energy:return "ENERGY";
    case Evidence::candidate:return "CANDIDATE";
    case Evidence::sync:return "SYNC";
    case Evidence::integrity_valid:return "INTEGRITY";
    case Evidence::identity_valid:return "IDENTITY";
    default:return "NONE";
  }
}
uint16_t evidence_color(Evidence e) {
  switch (e) {
    case Evidence::identity_valid:return kGreen;
    case Evidence::integrity_valid:return kCyan;
    case Evidence::candidate:case Evidence::sync:case Evidence::energy:return kAmber;
    default:return kMuted;
  }
}
void mhz(char (&out)[32], uint32_t hz) {
  std::snprintf(out, sizeof(out), "%lu.%06lu MHz", static_cast<unsigned long>(hz / 1000000u), static_cast<unsigned long>(hz % 1000000u));
}
void area(char (&out)[16], Protocol pr, uint8_t cc, bool ccv, uint8_t ran, bool ranv) {
  out[0] = 0;
  if (pr == Protocol::dmr && ccv) std::snprintf(out, sizeof(out), "CC%u", static_cast<unsigned>(cc));
  else if ((pr == Protocol::nxdn48 || pr == Protocol::nxdn96) && ranv) std::snprintf(out, sizeof(out), "RAN %u", static_cast<unsigned>(ran));
}
uint32_t current_frequency(const Snapshot& s, bool* known) {
  if (s.scan.current_frequency_valid && (running(s) || !s.has_frequency)) { *known = true; return s.scan.current_frequency_hz; }
  *known = s.has_frequency;
  return s.frequency_hz;
}
bool recorded_here(const Snapshot& s, uint32_t hz) {
  for (size_t i = 0; i < s.scan_hit_count && i < kScanHits; ++i)
    if (s.scan_hits[i].has_frequency && s.scan_hits[i].frequency_hz == hz && s.scan_hits[i].evidence >= Evidence::integrity_valid) return true;
  return false;
}

// ---- widgets: signature (what it shows) + draw (inside its own rect only) ----
uint32_t sig_status(const Snapshot& s) { Hash h; h.u32(static_cast<uint32_t>(s.scan.stage)); h.u32(static_cast<uint32_t>(s.receiver)); return h.h; }
void draw_status(Paint& p, Rect r, const Snapshot& s) {
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  p.text(scan_stage_name(s.scan.stage), r.x + 6, r.y + r.h / 2, stage_color(s.scan.stage), 3, r);
  p.text(receiver_name(s.receiver), r.x + r.w - 6 - static_cast<int>(std::strlen(receiver_name(s.receiver))) * 12, r.y + r.h / 2,
         s.receiver == Receiver::error ? kRed : kMuted, 2, r);
}
uint32_t sig_freq(const Snapshot& s) { bool k; Hash h; const uint32_t hz = current_frequency(s, &k); h.u32(hz); h.u32(k); return h.h; }
void draw_freq(Paint& p, Rect r, const Snapshot& s) {
  bool known; const uint32_t hz = current_frequency(s, &known);
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  if (known) { char f[32]; mhz(f, hz); p.text(f, r.x + 6, r.y + r.h / 2, kWhite, 4, r); }
  else p.text("FREQUENCY UNKNOWN", r.x + 6, r.y + r.h / 2, kAmber, 3, r);
}
uint32_t sig_plan(const Snapshot& s) {
  Hash h; h.u32(static_cast<uint32_t>(s.scan.mode)); h.str(s.scan.plan_name); h.u32(s.scan.channel_index); h.u32(s.scan.planned); h.u32(discover_first(s));
  h.u32(s.scan.est_pass_seconds); h.u32(s.scan.range_start_hz); h.u32(s.scan.range_end_hz); h.u32(s.scan.range_step_hz); return h.h;
}
void draw_plan(Paint& p, Rect r, const Snapshot& s) {
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  char t[96];
  if (s.scan.mode == ScanMode::unavailable) { p.label("NO SCAN PLAN", r.x + 6, r.y + r.h / 2, r); return; }
  if (discover_first(s)) { p.text("DISCOVER FIRST: NO SYSTEMS FOUND YET", r.x + 6, r.y + r.h / 2, kAmber, 2, r); return; }
  // Which scan type is chosen is shown in the picker (TYPE button); this line only says where in it the scan is.
  if (s.scan.channel_index && s.scan.planned) std::snprintf(t, sizeof(t), "CHANNEL %u OF %u", static_cast<unsigned>(s.scan.channel_index), static_cast<unsigned>(s.scan.planned));
  else std::snprintf(t, sizeof(t), "%u %s IN THE PLAN", static_cast<unsigned>(s.scan.planned), s.scan.planned == 1 ? "CHANNEL" : "CHANNELS");
  p.label(t, r.x + 6, r.y + r.h / 2, r);
  if (s.scan.est_pass_seconds) {       // an estimate (channels x settle + dwell), labelled as one
    const unsigned sec = s.scan.est_pass_seconds;
    char e[40]; std::snprintf(e, sizeof(e), "PASS ~%u:%02u", sec / 60, sec % 60);
    p.text(e, r.x + r.w - 6 - static_cast<int>(std::strlen(e)) * 12, r.y + r.h / 2, kMuted, 2, r);
  }
}
int bar_fill(const Snapshot& s, int w) {
  if (!s.scan.progress_valid || !s.scan.planned || !s.scan.channel_index) return 0;
  const long done = static_cast<long>(s.scan.channel_index) * w / static_cast<long>(s.scan.planned);
  return static_cast<int>(std::min<long>(w, std::max<long>(0, done)));
}
uint32_t sig_bar(const Snapshot& s, Rect r) { Hash h; h.u32(static_cast<uint32_t>(bar_fill(s, r.w - 2))); return h.h; }
void draw_bar(Paint& p, Rect r, const Snapshot& s) {
  p.g.fillRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, kBg);
  const int f = bar_fill(s, r.w - 2);
  if (f > 0) p.g.fillRect(r.x + 1, r.y + 1, f, r.h - 2, kCyan);
}
uint32_t sig_counts(const Snapshot& s) {
  Hash h; h.u32(s.scan.validated); h.u32(s.scan.candidates); h.u32(s.scan.new_this_session); h.u32(s.scan.passes); h.u32(s.scan.progress_valid); return h.h;
}
void draw_counts(Paint& p, Rect r, const Snapshot& s, Density d) {
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  const int items = d == Density::discovery_first ? 4 : 3;
  const int cw = r.w / items;
  const char* names[4] = {"VERIFIED", "SYNC", "NEW", "PASSES"};
  const unsigned vals[4] = {s.scan.validated, s.scan.candidates, s.scan.new_this_session, s.scan.passes};
  const uint16_t cols[4] = {kGreen, kAmber, kCyan, kWhite};
  for (int i = 0; i < items; ++i) {
    const Rect cell{r.x + i * cw, r.y, cw, r.h};
    char v[12]; std::snprintf(v, sizeof(v), "%u", vals[i]);
    // Label and value on one line at the normal text size (the old two-line, size-1 labels were too small to read).
    p.text(names[i], cell.x + 6, cell.y + cell.h / 2, kMuted, 2, cell);
    p.text(v, cell.x + 6 + static_cast<int>(std::strlen(names[i])) * 12 + 10, cell.y + cell.h / 2, vals[i] ? cols[i] : kMuted, 2, cell);
  }
}
Evidence ladder_level(const Snapshot& s) { return s.scan.stage == ScanStage::unavailable || s.scan.stage == ScanStage::ready ? Evidence::none : s.evidence; }
uint32_t sig_ladder(const Snapshot& s) {
  bool k; Hash h; h.u32(static_cast<uint32_t>(ladder_level(s))); h.u32(recorded_here(s, current_frequency(s, &k))); return h.h;
}
void draw_ladder(Paint& p, Rect r, const Snapshot& s) {
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  static const char* full[5] = {"CANDIDATE", "SYNC", "INTEGRITY", "IDENTITY", "RECORDED"};
  static const char* brief[5] = {"CAND", "SYNC", "INTEG", "IDENT", "REC"};       // when the full word does not fit the chip at the normal text size
  const Evidence lvl = ladder_level(s);
  bool k; const bool rec = recorded_here(s, current_frequency(s, &k));
  const bool reached[5] = {lvl >= Evidence::candidate, lvl >= Evidence::sync, lvl >= Evidence::integrity_valid, lvl >= Evidence::identity_valid, rec};
  const uint16_t col[5] = {kAmber, kAmber, kCyan, kGreen, kGreen};
  const int cw = r.w / 5;
  for (int i = 0; i < 5; ++i) {
    const Rect c{r.x + i * cw + 2, r.y + 2, cw - 6, r.h - 4};
    p.g.fillRoundRect(c.x, c.y, c.w, c.h, 5, reached[i] ? kSelected : kPanel);
    p.g.drawRoundRect(c.x, c.y, c.w, c.h, 5, reached[i] ? col[i] : kEdge);
    const bool fits = static_cast<int>(std::strlen(full[i])) * 12 + 16 <= c.w;
    p.text(fits ? full[i] : brief[i], c.x + 8, c.y + c.h / 2, reached[i] ? col[i] : kMuted, 2, c);
  }
}
struct Reason { Disabled d; const char* what; };
Reason pick_reason(const Snapshot& s, const UiState& u) {
  const ActionState start = action_state(ActionKind::scan, s, u);
  if (!start.enabled) return {start.reason, "START"};
  if (!running(s)) {
    const ActionState sv = action_state(ActionKind::save_channel, s, u);
    if (!sv.enabled && s.scan_hit_count) return {sv.reason, "SAVE"};
    return {Disabled::none, ""};
  }
  const ActionState sv = action_state(ActionKind::save_channel, s, u);
  if (!sv.enabled && s.scan_hit_count && sv.reason != Disabled::no_storage) return {sv.reason, "SAVE"};
  return {Disabled::none, ""};
}
uint32_t sig_reason(const Snapshot& s, const UiState& u) {
  const Reason r = pick_reason(s, u); Hash h; h.u32(static_cast<uint32_t>(r.d)); h.str(r.what); return h.h;
}
void draw_reason(Paint& p, Rect r, const Snapshot& s, const UiState& u) {
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  const Reason why = pick_reason(s, u);
  char t[64];
  if (why.d != Disabled::none) { std::snprintf(t, sizeof(t), "%s: %s", why.what, disabled_text(why.d)); p.text(t, r.x + 6, r.y + r.h / 2, kAmber, 2, r); }
}
struct BtnSpec { const char* label; bool enabled; bool selected; };
BtnSpec button_spec(int w, const Snapshot& s, const UiState& u) {
  const bool run = running(s);
  switch (w) {
    case w_start: return {run || s.discover_running ? "STOP SCAN" : "START SCAN",
                          action_state(ActionKind::scan, s, u).enabled, false};
    case w_hold: return {s.scan_on_hold ? "RESUME" : "HOLD", action_state(ActionKind::toggle_hold, s, u).enabled, s.scan_on_hold};
    case w_skip: return {"SKIP", action_state(ActionKind::skip_frequency, s, u).enabled, false};
    case w_save: return {"SAVE", action_state(ActionKind::save_channel, s, u).enabled, false};
    case w_prev: return {"TYPE", true, plan_picker_shown(s, u)};
    case w_discover: return {"DISCOVER", true, discover_first(s)};     // highlighted until a discovery has found something
    default:     return {"PLAN >", action_state(ActionKind::plan_next, s, u).enabled, false};
  }
}
uint32_t sig_button(int w, const Snapshot& s, const UiState& u) {
  const BtnSpec b = button_spec(w, s, u); Hash h; h.str(b.label); h.u32(b.enabled); h.u32(b.selected); return h.h;
}
void draw_button(Paint& p, Rect r, int w, const Snapshot& s, const UiState& u) {
  const BtnSpec b = button_spec(w, s, u);
  p.button(b.label, r, b.enabled, b.selected);
}
uint32_t sig_row(size_t i, const Snapshot& s, const UiState& u) {
  Hash h; const bool sel = i < s.scan_hit_count && u.selected_scan_hit == i;
  h.u32(sel); h.u32(s.scan_hit_count == 0 && i == 0);
  if (i < s.scan_hit_count && i < kScanHits) {
    const ScanHit& x = s.scan_hits[i];
    h.u32(static_cast<uint32_t>(x.protocol)); h.u32(static_cast<uint32_t>(x.evidence)); h.u32(x.frequency_hz); h.u32(x.has_frequency);
    h.u32(x.colour_code | (x.colour_code_valid ? 0x100u : 0u) | (x.ran << 9) | (x.ran_valid ? 0x20000u : 0u));
    h.u32(x.seen_count); h.u32(x.is_new); h.u32(x.saved); h.str(x.last_time);
  }
  return h.h;
}
void draw_row(Paint& p, Rect r, size_t i, const Snapshot& s, const UiState& u) {
  const bool has = i < s.scan_hit_count && i < kScanHits;
  const bool sel = has && u.selected_scan_hit == i;
  p.g.fillRoundRect(r.x, r.y, r.w, r.h, 5, sel ? kSelected : kPanel);
  if (!has) { if (i == 0 && s.scan_hit_count == 0) p.label("NOTHING DISCOVERED YET", r.x + 10, r.y + r.h / 2, r); return; }
  const ScanHit& h = s.scan_hits[i];
  char ar[16]; area(ar, h.protocol, h.colour_code, h.colour_code_valid, h.ran, h.ran_valid);
  p.text(protocol_name(h.protocol), r.x + 10, r.y + 14, evidence_color(h.evidence), 2, r);
  if (ar[0]) p.text(ar, r.x + 150, r.y + 14, kWhite, 2, r);
  const char* ev = short_evidence(h.evidence);
  p.text(ev, r.x + r.w - 10 - static_cast<int>(std::strlen(ev)) * 12, r.y + 14, evidence_color(h.evidence), 2, r);
  char f[32], line[64];
  if (h.has_frequency) mhz(f, h.frequency_hz); else std::snprintf(f, sizeof(f), "FREQUENCY UNKNOWN");
  if (h.seen_count > 1) std::snprintf(line, sizeof(line), "%s  x%u%s%s", f, static_cast<unsigned>(h.seen_count), h.last_time[0] ? "  " : "", h.last_time);
  else std::snprintf(line, sizeof(line), "%s%s%s", f, h.last_time[0] ? "  " : "", h.last_time);
  p.label(line, r.x + 10, r.y + 36, r);
  // NEW / SAVED sit on the first line between the area code and the evidence label, so the second line (frequency, count, last time) never collides with them.
  if (h.saved) p.text("SAVED", r.x + 214, r.y + 14, kGreen, 2, r);
  else if (h.is_new) p.text("NEW", r.x + 214, r.y + 14, kCyan, 2, r);
}
uint32_t sig_detail(const Snapshot& s, const UiState& u) {
  Hash h; h.u32(u.selected_scan_hit); h.u32(u.selected_scan_hit < s.scan_hit_count);
  if (u.selected_scan_hit < s.scan_hit_count && u.selected_scan_hit < kScanHits) {
    const ScanHit& x = s.scan_hits[u.selected_scan_hit];
    h.u32(static_cast<uint32_t>(x.protocol)); h.u32(static_cast<uint32_t>(x.evidence)); h.u32(x.frequency_hz);
    h.u32(x.colour_code | (x.colour_code_valid ? 0x100u : 0u) | (x.ran << 9) | (x.ran_valid ? 0x20000u : 0u) | (x.timeslot << 18) | (x.timeslot_valid ? 0x1000000u : 0u));
    h.u32(x.source_id); h.u32(x.destination_id); h.u32(x.has_source | (x.has_destination << 1) | (x.group_call << 2));
    h.u32(static_cast<uint32_t>(x.nxdn_channel) | (x.nxdn_channel_valid ? 0x100u : 0u)); h.u32(x.seen_count); h.str(x.first_time); h.str(x.last_time);
  }
  return h.h;
}
void draw_detail(Paint& p, Rect r, const Snapshot& s, const UiState& u) {
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  if (u.selected_scan_hit >= s.scan_hit_count || u.selected_scan_hit >= kScanHits) {
    p.label("TAP A SIGNAL ABOVE FOR DETAILS", r.x + 8, r.y + 18, r); return;
  }
  const ScanHit& h = s.scan_hits[u.selected_scan_hit];
  const bool ident = h.evidence == Evidence::identity_valid;
  int y = r.y + 14;
  char t[64];
  p.text(evidence_name(h.evidence), r.x + 8, y, evidence_color(h.evidence), 2, r); y += 28;
  if (h.protocol == Protocol::dmr) {
    char ar[16]; area(ar, h.protocol, h.colour_code, h.colour_code_valid, h.ran, h.ran_valid);
    std::snprintf(t, sizeof(t), "%s  %s", ar[0] ? ar : "CC UNKNOWN", h.timeslot_valid && (h.timeslot == 1 || h.timeslot == 2) ? (h.timeslot == 1 ? "TS1" : "TS2") : "TS UNKNOWN");
    p.text(t, r.x + 8, y, kWhite, 2, r); y += 28;
    if (ident && h.has_source) std::snprintf(t, sizeof(t), "SRC %lu", static_cast<unsigned long>(h.source_id)); else std::snprintf(t, sizeof(t), "SRC UNKNOWN");
    p.text(t, r.x + 8, y, ident && h.has_source ? kGreen : kAmber, 2, r); y += 28;
    if (ident && h.has_destination) std::snprintf(t, sizeof(t), "%s %lu  %s", h.group_call ? "TG" : "DST", static_cast<unsigned long>(h.destination_id), h.group_call ? "GROUP" : "PRIVATE");
    else std::snprintf(t, sizeof(t), "DST UNKNOWN");
    p.text(t, r.x + 8, y, ident && h.has_destination ? kGreen : kAmber, 2, r); y += 28;
  } else if (h.protocol == Protocol::nxdn48 || h.protocol == Protocol::nxdn96) {
    char ar[16]; area(ar, h.protocol, h.colour_code, h.colour_code_valid, h.ran, h.ran_valid);
    std::snprintf(t, sizeof(t), "%s  %s", ar[0] ? ar : "RAN UNKNOWN", protocol_name(h.protocol));
    p.text(t, r.x + 8, y, kWhite, 2, r); y += 28;
    p.text(h.nxdn_channel_valid && h.evidence >= Evidence::integrity_valid ? nxdn_channel_name(h.nxdn_channel) : "CHANNEL TYPE UNKNOWN", r.x + 8, y, kWhite, 2, r); y += 28;
  } else {
    p.label("NO PROTOCOL FIELDS VERIFIED", r.x + 8, y, r); y += 28;
  }
  if (h.first_time[0] || h.last_time[0]) {
    std::snprintf(t, sizeof(t), "FIRST %s  LAST %s", h.first_time[0] ? h.first_time : "?", h.last_time[0] ? h.last_time : "?");
    p.label(t, r.x + 8, y, r); y += 26;
  }
  if (h.seen_count) { std::snprintf(t, sizeof(t), "OBSERVED %u TIMES", static_cast<unsigned>(h.seen_count)); p.label(t, r.x + 8, y, r); }
}

// The mode badge: which kind of scan this is, at a glance (MONITOR green, HOLD amber, DISCOVERY and SAVED LIST cyan, SWEEP amber, stopped grey).
uint32_t sig_mode(const Snapshot& s) { const live_common::ModeInfo m = live_common::scan_mode_info(s); Hash h; h.str(m.name); h.str(m.state); h.u32(m.color); return h.h; }
void draw_mode(Paint& p, Rect r, const Snapshot& s) {
  const live_common::ModeInfo m = live_common::scan_mode_info(s);
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  p.g.fillRect(r.x + 4, r.y + 6, 5, r.h - 12, m.color);
  p.text(m.name, r.x + 18, r.y + r.h / 2, m.color, 3, r);
  p.text(m.state, r.x + 310, r.y + r.h / 2, kWhite, 2, r);   // a fixed column: the longest name (16 characters at 18 px) ends before it
}
uint32_t sig_trace(const Snapshot& s, const UiState& u) { Hash h; h.u32(s.rf_trace_on && live_common::scan_is_running(s)); for (size_t i = 0; i < Snapshot::kFollowTrace; ++i) h.u32(s.follow_trace[i]); h.u32(sig_reason(s, u)); return h.h; }
void draw_trace(Paint& p, Rect r, const Snapshot& s, const UiState& u) {
  live_common::rf_trace(p, s, r, s.rf_trace_on && live_common::scan_is_running(s));   // real receiver data, no pre-clear: every bar is overdrawn whole
  const Reason why = pick_reason(s, u);                                              // why a control is off: drawn over the top of the strip, never a standing sentence
  if (why.d != Disabled::none) {
    char t[64]; std::snprintf(t, sizeof(t), "%s: %s", why.what, disabled_text(why.d));
    p.fillRect(r.x, r.y, r.w, 26, kPanel);
    p.text(t, r.x + 6, r.y + 13, kAmber, 2, r);
  }
}
// ---- the plan picker (right-hand card): which scan plan to use, before the scan starts ----
// Two lines of at most 32 characters (the card is 406 px wide at 12 px a character).
void plan_blurb(const Snapshot& s, const char*& l1, const char*& l2) {
  if (std::strncmp(s.scan.plan_name, "MONITOR", 7) == 0) { l1 = "Visits the systems DISCOVERY"; l2 = "already found."; }
  else if (std::strncmp(s.scan.plan_name, "SAVED LIST", 10) == 0) { l1 = "Visits the channels you saved."; l2 = ""; }
  else { l1 = "Sweeps every channel in this"; l2 = "range. Slow, finds new systems."; }
}
uint32_t sig_picker(const Snapshot& s, const UiState& u) {
  Hash h; h.u32(plan_picker_shown(s, u)); h.str(s.scan.plan_name); h.u32(static_cast<uint32_t>(s.scan.mode)); h.u32(s.scan.plan_option | (s.scan.plan_options << 8));
  h.u32(s.scan.planned); h.u32(s.scan.est_pass_seconds);
  h.u32(action_state(ActionKind::plan_prev, s, u).enabled); h.u32(action_state(ActionKind::plan_next, s, u).enabled);
  h.u32(static_cast<uint32_t>(action_state(ActionKind::plan_next, s, u).reason)); return h.h;
}
void draw_picker(Paint& p, const Snapshot& s, const UiState& u) {
  const Geometry g = scan_layout::geometry(u.density);
  const Rect r = g.picker;
  p.g.fillRect(r.x, r.y, r.w, r.h, kPanel);
  char t[80];
  if (s.scan.mode == ScanMode::unavailable) {                                       // no scanner yet: the same layout, every control off, and the reason
    p.label("NO SCAN TYPE SELECTED", r.x + 8, r.y + 18, r);
    p.label("Nothing to scan yet: the saved", r.x + 8, r.y + 52, r);
    p.label("list is empty or the receiver", r.x + 8, r.y + 80, r);
    p.label("is not ready. Pick a type with", r.x + 8, r.y + 108, r);
    p.label("PREV and NEXT.", r.x + 8, r.y + 136, r);
    p.button("< PREV", g.pick_prev, action_state(ActionKind::plan_prev, s, u).enabled);
    p.button("NEXT >", g.pick_next, action_state(ActionKind::plan_next, s, u).enabled);
    p.button("DONE", g.pick_done, true);
    return;
  }
  if (s.scan.plan_options > 1) std::snprintf(t, sizeof(t), "TYPE %u OF %u", static_cast<unsigned>(s.scan.plan_option) + 1u, static_cast<unsigned>(s.scan.plan_options));
  else std::snprintf(t, sizeof(t), "ONE TYPE");
  p.label(t, r.x + 8, r.y + 16, r);
  p.text(s.scan.plan_name[0] ? s.scan.plan_name : "-", r.x + 8, r.y + 48, kWhite, 2, r);
  std::snprintf(t, sizeof(t), "%s  %u %s", scan_mode_name(s.scan.mode), static_cast<unsigned>(s.scan.planned), s.scan.planned == 1 ? "CHANNEL" : "CHANNELS");
  p.text(t, r.x + 8, r.y + 80, kCyan, 2, r);
  if (s.scan.est_pass_seconds) { std::snprintf(t, sizeof(t), "ONE PASS ABOUT %u:%02u", static_cast<unsigned>(s.scan.est_pass_seconds / 60), static_cast<unsigned>(s.scan.est_pass_seconds % 60)); p.label(t, r.x + 8, r.y + 108, r); }
  const char *b1, *b2;
  plan_blurb(s, b1, b2);
  p.label(b1, r.x + 8, r.y + 140, r);
  p.label(b2, r.x + 8, r.y + 168, r);
  const ActionState pv = action_state(ActionKind::plan_prev, s, u), nx = action_state(ActionKind::plan_next, s, u);
  p.button("< PREV", g.pick_prev, pv.enabled);
  p.button("NEXT >", g.pick_next, nx.enabled);
  p.button("DONE", g.pick_done, true);
  if (!pv.enabled && !nx.enabled) p.text(disabled_text(nx.reason), r.x + 8, g.pick_prev.y - 18, kAmber, 2, r);
}
Rect rect_of(const Geometry& g, int w) {
  switch (w) {
    case w_status:return g.status; case w_freq:return g.freq; case w_plan:return g.plan; case w_bar:return g.bar;
    case w_counts:return g.counts; case w_ladder:return g.ladder; case w_reason:return g.reason;
    case w_start:return g.start; case w_hold:return g.hold; case w_skip:return g.skip; case w_save:return g.save;
    case w_prev:return g.plan_prev; case w_next:return g.plan_next; case w_discover:return g.discover; case w_detail:return g.detail;
    case w_mode:return g.mode; case w_trace:return g.trace; case w_picker:return g.picker;
    default:return g.row[w - w_row0];
  }
}
uint32_t signature(int w, const Snapshot& s, const UiState& u, const Geometry& g) {
  switch (w) {
    case w_status:return sig_status(s); case w_freq:return sig_freq(s); case w_plan:return sig_plan(s); case w_bar:return sig_bar(s, g.bar);
    case w_counts:return sig_counts(s); case w_ladder:return sig_ladder(s); case w_reason:return sig_reason(s, u);
    case w_start:case w_hold:case w_skip:case w_save:case w_prev:case w_next:case w_discover:return sig_button(w, s, u);
    case w_detail:return sig_detail(s, u);
    case w_mode:return sig_mode(s); case w_trace:return g.trace.h ? sig_trace(s, u) : 0u; case w_picker:return sig_picker(s, u);
    default:return sig_row(static_cast<size_t>(w - w_row0), s, u);
  }
}
void draw_widget(int w, Paint& p, Rect r, const Snapshot& s, const UiState& u) {
  switch (w) {
    case w_status:draw_status(p, r, s); break;
    case w_freq:draw_freq(p, r, s); break;
    case w_plan:draw_plan(p, r, s); break;
    case w_bar:draw_bar(p, r, s); break;
    case w_counts:draw_counts(p, r, s, u.density); break;
    case w_ladder:draw_ladder(p, r, s); break;
    case w_reason:draw_reason(p, r, s, u); break;
    case w_start:case w_hold:case w_skip:case w_save:case w_prev:case w_next:case w_discover:draw_button(p, r, w, s, u); break;
    case w_detail:draw_detail(p, r, s, u); break;
    case w_mode:draw_mode(p, r, s); break;
    case w_trace:draw_trace(p, r, s, u); break;
    case w_picker:draw_picker(p, s, u); break;
    default:draw_row(p, r, static_cast<size_t>(w - w_row0), s, u); break;
  }
}
}  // namespace

ScanView::~ScanView() { release(); }

void ScanView::release() {
  entered_ = false;
#if defined(ESP_PLATFORM)
  delete wide_spr_;
  wide_spr_ = nullptr;
  delete tall_spr_;
  tall_spr_ = nullptr;
#endif
}

#if defined(ESP_PLATFORM)
lgfx::LGFX_Sprite* ScanView::sprite_for(Rect r) {
  auto ensure = [](lgfx::LGFX_Sprite*& spr, int w, int h) -> lgfx::LGFX_Sprite* {
    if (spr) return spr;
    auto* s = new lgfx::LGFX_Sprite();
    s->setColorDepth(16);
    s->setPsram(true);
    if (!s->createSprite(w, h)) {
      delete s;
      return nullptr;
    }
    spr = s;
    return spr;
  };
  if (r.w <= 800 && r.h <= 68) return ensure(wide_spr_, 800, 68);
  if (r.w <= 610 && r.h <= 220) return ensure(tall_spr_, 610, 220);
  return nullptr;
}
#endif

int ScanView::paint(lgfx::LovyanGFX& display, const Snapshot& s, const UiState& u, bool force) {
  Paint p{display};
  const Geometry g = scan_layout::geometry(u.density);
  int painted = 0;
  const bool pick = plan_picker_shown(s, u);
  const bool right_changed = force || pick != picker_shown_;      // the right-hand card swaps between the plan picker and the signal list
  if (right_changed) {   // static layout: cards, titles, the progress bar outline, the footer note. Painted once per entry (the right card again when it swaps).
    if (force) p.card(g.a);
    p.card(g.b);
    if (pick) {
      p.title("SELECT SCAN TYPE", g.b.x + 18, g.list_title_y, g.b);
      p.label("Pick a type, then START SCAN.", g.b.x + 18, g.footer_y, g.b);
    } else {
      p.title("DISCOVERED SIGNALS", g.b.x + 18, g.list_title_y, g.b);
      p.title("SIGNAL DETAILS", g.b.x + 18, g.detail_title_y, g.b);
      p.label("Candidates are never identities.", g.b.x + 18, g.footer_y, g.b);
    }
    if (force) display.drawRoundRect(g.bar.x, g.bar.y, g.bar.w, g.bar.h, 3, kEdge);
    picker_shown_ = pick;
  }
  for (int w = 0; w < w_count; ++w) {
    const bool in_right = (w >= w_row0);                          // the signal rows, the details and the plan picker live in the right-hand card
    if (in_right && (w == w_picker) != pick) continue;           // only the layout that is showing
    const uint32_t sg = signature(w, s, u, g);
    if (!(force || (in_right && right_changed)) && sg == sig_[w]) continue;
    sig_[w] = sg;
    if (w == w_trace && !g.trace.h) continue;     // no room for the strip in the analysis density
    const Rect r = rect_of(g, w);
    if (r.w <= 0 || r.h <= 0) continue;            // a widget this density does not have
#if defined(ESP_PLATFORM)
    if (w != w_trace && r.w > 0 && r.h > 0) {
      if (auto* spr = sprite_for(r)) {
        spr->fillRect(0, 0, r.w, r.h, kPanel);
        Paint sp{*spr};
        draw_widget(w, sp, Rect{0, 0, r.w, r.h}, s, u);
        if (w == w_bar) {
          spr->drawRoundRect(0, 0, r.w, r.h, 3, kEdge);
          display.setClipRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2);
        } else {
          display.setClipRect(r.x, r.y, r.w, r.h);
        }
        spr->pushSprite(&display, r.x, r.y);
        display.clearClipRect();
        ++painted;
        continue;
      }
    }
#endif
    draw_widget(w, p, r, s, u);
    ++painted;
  }
  return painted;
}
int ScanView::enter(lgfx::LovyanGFX& g, const Snapshot& s, const UiState& u) { entered_ = true; return paint(g, s, u, true); }
int ScanView::update(lgfx::LovyanGFX& g, const Snapshot& s, const UiState& u) { return entered_ ? paint(g, s, u, false) : enter(g, s, u); }

Action ScanView::touch(int32_t x, int32_t y, const Snapshot& s, const UiState& u) const {
  using layout::Rect;
  const Geometry g = scan_layout::geometry(u.density);
  struct B { Rect r; ActionKind k; };
  if (g.freq.contains(x, y)) return {ActionKind::open_keypad, 0};      // tap the frequency: direct tune
  const bool pick = plan_picker_shown(s, u);
  const B buttons[] = {{g.start, ActionKind::scan}, {g.hold, ActionKind::toggle_hold}, {g.skip, ActionKind::skip_frequency},
                       {g.save, ActionKind::save_channel}, {g.plan_prev, ActionKind::toggle_plan},
                       {g.discover, ActionKind::open_discover}};
  if (pick) {                                                       // the plan picker's own buttons
    if (g.pick_prev.contains(x, y)) return action_state(ActionKind::plan_prev, s, u).enabled ? Action{ActionKind::plan_prev, 0} : Action{};
    if (g.pick_next.contains(x, y)) return action_state(ActionKind::plan_next, s, u).enabled ? Action{ActionKind::plan_next, 0} : Action{};
    if (g.pick_done.contains(x, y)) return {ActionKind::toggle_plan, 0};
  }
  for (const B& b : buttons)
    if (b.r.contains(x, y)) {
      if (!action_state(b.k, s, u).enabled) return {};      // a disabled control does nothing; the screen says why
      return {b.k, b.k == ActionKind::save_channel ? u.selected_scan_hit : static_cast<uint8_t>(0)};
    }
  const unsigned n = pick ? 0u : std::min<unsigned>(s.scan_hit_count, kScanHits);
  for (unsigned i = 0; i < n; ++i)
    if (g.row[i].contains(x, y)) return {ActionKind::select_scan_hit, static_cast<uint8_t>(i)};
  return {};
}

}  // namespace orcsdr::digital_voice_ui
