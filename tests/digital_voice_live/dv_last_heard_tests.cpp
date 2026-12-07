// Host tests for persistent confirmed-voice Last Heard (dv_last_heard.hpp).
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "dv_last_heard.hpp"

#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

using namespace orcsdr::dv_last_heard;
using orcsdr::digital_voice_ui::Evidence;
using orcsdr::digital_voice_ui::Heard;
using orcsdr::digital_voice_ui::Origin;
using orcsdr::digital_voice_ui::Protocol;
using orcsdr::digital_voice_ui::kHistory;

namespace {

Heard make_dmr(uint32_t hz, uint32_t src, uint32_t dst, uint8_t cc, uint8_t ts, const char* utc, const char* label = "") {
  Heard h{};
  h.protocol = Protocol::dmr;
  h.evidence = (src || dst) ? Evidence::identity_valid : Evidence::integrity_valid;
  h.origin = Origin::live;
  h.frequency_hz = hz;
  h.source_id = src;
  h.destination_id = dst;
  h.has_source = src != 0;
  h.has_destination = dst != 0;
  h.colour_code = cc;
  h.colour_code_valid = true;
  h.timeslot = ts;
  h.timeslot_valid = ts != 0;
  h.group_call = true;
  if (utc && utc[0]) {
    h.has_time = true;
    std::snprintf(h.time_utc, sizeof(h.time_utc), "%s", utc);
  }
  if (label && label[0]) {
    std::snprintf(h.label, sizeof(h.label), "%s", label);
  }
  return h;
}

void test_upsert_order_dedupe_and_upgrade() {
  Heard rows[kHistory]{};
  uint8_t count = 0;

  // Reject invalid entries (unknown protocol or zero frequency).
  Heard invalid{};
  CHECK(!upsert(rows, count, kHistory, invalid));
  CHECK(count == 0);

  // Insert an initial confirmed voice call before ID arrives (ID UNKNOWN).
  const Heard unk = make_dmr(453000000u, 0, 0, 1, 1, "12:00:01");
  CHECK(upsert(rows, count, kHistory, unk, true));
  CHECK(count == 1 && !rows[0].has_source && rows[0].frequency_hz == 453000000u);

  // Late-entry identity arrives on the same channel & slot -> upgrades in place instead of duplicating.
  const Heard id1 = make_dmr(453000000u, 3024109u, 99u, 1, 1, "12:00:02", "DISPATCH");
  CHECK(upsert(rows, count, kHistory, id1, true));
  CHECK(count == 1);
  CHECK(rows[0].evidence == Evidence::identity_valid && rows[0].source_id == 3024109u && rows[0].destination_id == 99u);
  CHECK(std::strcmp(rows[0].label, "DISPATCH") == 0);

  // Second distinct call moves to index 0 (newest first).
  const Heard id2 = make_dmr(453012500u, 100001u, 500u, 2, 2, "12:01:00");
  CHECK(upsert(rows, count, kHistory, id2, true));
  CHECK(count == 2);
  CHECK(rows[0].source_id == 100001u && rows[1].source_id == 3024109u);

  // Re-hearing id1 without label preserves its existing label and promotes it to index 0.
  const Heard id1_again = make_dmr(453000000u, 3024109u, 99u, 1, 1, "12:02:00");
  CHECK(upsert(rows, count, kHistory, id1_again, true));
  CHECK(count == 2);
  CHECK(rows[0].source_id == 3024109u && std::strcmp(rows[0].label, "DISPATCH") == 0);
  CHECK(std::strcmp(rows[0].time_utc, "12:02:00") == 0);

  // Conflicting valid timeslot or colour code must not merge with an existing row.
  const Heard id1_ts2 = make_dmr(453000000u, 3024109u, 99u, 1, 2, "12:02:10");
  CHECK(upsert(rows, count, kHistory, id1_ts2, false));
  CHECK(count == 3 && rows[0].timeslot == 2 && rows[1].timeslot == 1);

  // An older unknown row (not at index 0) must not be upgraded by a later unrelated call.
  const Heard unk_old = make_dmr(460050000u, 0, 0, 3, 1, "12:03:00");
  CHECK(upsert(rows, count, kHistory, unk_old, false));
  CHECK(upsert(rows, count, kHistory, make_dmr(460575000u, 555u, 666u, 3, 1, "12:03:05"), false));
  const uint8_t before_cnt = count;
  CHECK(upsert(rows, count, kHistory, make_dmr(460050000u, 777u, 888u, 3, 1, "12:03:10"), true));
  CHECK(count == before_cnt + 1);
}

void test_capacity_bound() {
  Heard rows[kHistory]{};
  uint8_t count = 0;
  for (uint32_t i = 0; i < kHistory + 10; ++i) {
    CHECK(upsert(rows, count, kHistory, make_dmr(450000000u + i * 12500u, 1000u + i, 2000u + i, 1, 1, "10:00:00")));
  }
  CHECK(count == kHistory);
  CHECK(rows[0].source_id == 1000u + kHistory + 9u);
  CHECK(rows[kHistory - 1].source_id == 1010u);
}

void test_serialize_roundtrip_and_malformed_lines() {
  Heard src_rows[kHistory]{};
  uint8_t count = 0;
  CHECK(upsert(src_rows, count, kHistory, make_dmr(453000000u, 3024109u, 99u, 1, 1, "12:34:56", "FIRE\tTAC\n1")));

  Heard ysf{};
  ysf.protocol = Protocol::ysf;
  ysf.evidence = Evidence::identity_valid;
  ysf.origin = Origin::live;
  ysf.frequency_hz = 445087500u;
  ysf.has_time = true;
  std::snprintf(ysf.time_utc, sizeof(ysf.time_utc), "12:35:10");
  std::snprintf(ysf.label, sizeof(ysf.label), "K7TEST");
  CHECK(upsert(src_rows, count, kHistory, ysf));

  Heard nxdn{};
  nxdn.protocol = Protocol::nxdn48;
  nxdn.evidence = Evidence::integrity_valid;
  nxdn.origin = Origin::live;
  nxdn.frequency_hz = 152685000u;
  nxdn.ran = 17;
  nxdn.ran_valid = true;
  CHECK(upsert(src_rows, count, kHistory, nxdn));

  char buf[kMaxSerializedBytes]{};
  const size_t n = serialize(src_rows, count, buf, sizeof(buf));
  CHECK(n > 0 && n < sizeof(buf));

  // Append malformed / out-of-range lines to confirm parser skips them safely.
  char noisy[kMaxSerializedBytes]{};
  const int m = std::snprintf(noisy, sizeof(noisy),
                              "%s"
                              "bad line without tabs\n"
                              "99\t5\t0\t450000000\t1\t2\t3\t1\t1\t0\t12:00:00\tBADPROTO\n"
                              "3\t5\t0\t0\t1\t2\t3\t1\t1\t0\t12:00:00\tZEROFREQ\n",
                              buf);
  CHECK(m > 0);

  Heard dst_rows[kHistory]{};
  const size_t parsed = deserialize(noisy, static_cast<size_t>(m), dst_rows, kHistory);
  CHECK(parsed == 3);

  // Row 0: NXDN48
  CHECK(dst_rows[0].protocol == Protocol::nxdn48 && dst_rows[0].frequency_hz == 152685000u &&
        dst_rows[0].ran_valid && dst_rows[0].ran == 17 && !dst_rows[0].has_time);
  // Row 1: YSF
  CHECK(dst_rows[1].protocol == Protocol::ysf && dst_rows[1].frequency_hz == 445087500u &&
        dst_rows[1].has_time && std::strcmp(dst_rows[1].time_utc, "12:35:10") == 0 &&
        std::strcmp(dst_rows[1].label, "K7TEST") == 0);
  // Row 2: DMR (sanitized tabs/newlines in label)
  CHECK(dst_rows[2].protocol == Protocol::dmr && dst_rows[2].source_id == 3024109u &&
        dst_rows[2].destination_id == 99u && dst_rows[2].colour_code == 1 && dst_rows[2].timeslot == 1 &&
        dst_rows[2].group_call && std::strcmp(dst_rows[2].label, "FIRE TAC 1") == 0);
}

}  // namespace

int main() {
  test_upsert_order_dedupe_and_upgrade();
  test_capacity_bound();
  test_serialize_roundtrip_and_malformed_lines();
  std::puts("PASS dv_last_heard_tests");
  return 0;
}
