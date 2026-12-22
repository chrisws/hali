// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// cpu_info unit tests.
//
// Deliberately host-independent. topology() is never called: on the development
// machine /proc/cpuinfo describes a Zen 2 part with SMT, so probing the live
// host would test this machine's topology rather than the parser, and would give
// different answers on an ARM board, in a container, or in CI. Every fixture is
// embedded in this file, and the heuristic tests build Topology values directly.
//
// CHECK() is used instead of assert() because the test binary is configured with
// CMAKE_BUILD_TYPE=Release, whose default flags include -DNDEBUG, which compiles
// assert() out entirely and would make every expectation here vacuous. CHECK()
// throws, which run_htp_test() reports as FAIL.
#include <cstdint>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include "core/cpu_info.h"
#include "core/model_tune.h"
using namespace std;
//
// Failing check that survives NDEBUG. Reports the expression and the line so a
// failure is actionable from the runner's single-line output.
//
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      throw std::runtime_error(std::string("check failed at line ") + \
                               std::to_string(__LINE__) + ": " + #cond); \
    } \
  } while (false)
//
// One processor stanza in the shape /proc/cpuinfo uses. Tabs precede the colon
// and keys are padded, so the trim() path is exercised as it is on real hardware
// ("cpu MHz\t\t: 2200.000").
//
static string stanza(int processor, int physical_id, int core_id, int cpu_cores,
                     int siblings, const string &model, const string &l2,
                     float mhz, bool with_ids) {
  ostringstream ss;
  ss << "processor\t: " << processor << "\n"
     << "model name\t: " << model << "\n"
     << "cpu family\t: 23\n"
     << "cache size\t: " << l2 << "\n";
  if (with_ids) {
    ss << "physical id\t: " << physical_id << "\n"
       << "core id\t\t: " << core_id << "\n";
  }
  ss << "siblings\t: " << siblings << "\n"
     << "cpu cores\t: " << cpu_cores << "\n"
     << "cpu MHz\t\t: " << mhz << "\n\n";
  return ss.str();
}
//
// 8 physical cores, 16 logical threads (SMT x2), one socket. This reproduces the
// topology the tuning work was originally based on, as text.
//
static string cpuinfo_smt_single() {
  ostringstream ss;
  for (int i = 0; i < 16; i++) {
    const float mhz = (i % 2 == 0) ? 2200.0f : 2791.0f;
    ss << stanza(i, 0, i % 8, 8, 16, "AMD Ryzen 7 3700X 8-Core Processor",
                 "512 KB", mhz, true);
  }
  return ss.str();
}
//
// 2 sockets x 8 cores x 2 threads = 32 logical. Distinct (physical id, core id)
// pairs must not collapse the two sockets into one.
//
static string cpuinfo_smt_dual() {
  ostringstream ss;
  for (int s = 0; s < 2; s++) {
    for (int c = 0; c < 8; c++) {
      for (int t = 0; t < 2; t++) {
        ss << stanza(s * 16 + c * 2 + t, s, c, 8, 16,
                     "AMD EPYC 7302 16-Core Processor", "512 KB", 3000.0f, true);
      }
    }
  }
  return ss.str();
}
//
// ARM-style report: no physical id or core id lines, and siblings equals cpu
// cores because there is no SMT. physical_cores must come from the
// "cpu cores" * sockets fallback, and smt_ratio of 1 must skip the discount.
//
static string cpuinfo_no_smt() {
  ostringstream ss;
  for (int i = 0; i < 8; i++) {
    ss << stanza(i, 0, 0, 8, 8, "ARM Cortex-A76", "1024 KB", 1800.0f, false);
  }
  return ss.str();
}
//
// Unit suffix parsing. A bare number is KiB; an unrecognised unit is bytes.
//
static void test_parse_cache_kib() {
  CHECK(cpu_info::parse_cache_kib("512 KB") == 512);
  CHECK(cpu_info::parse_cache_kib("32768K") == 32768);
  CHECK(cpu_info::parse_cache_kib("32M") == 32 * 1024);
  CHECK(cpu_info::parse_cache_kib("1G") == 1024 * 1024);
  CHECK(cpu_info::parse_cache_kib("2048") == 2048);
  CHECK(cpu_info::parse_cache_kib("4096 B") == 4);
  CHECK(cpu_info::parse_cache_kib("  512 KB  ") == 512);
  CHECK(cpu_info::parse_cache_kib("") == 0);
  CHECK(cpu_info::parse_cache_kib("??") == 0);
  cout << "test_parse_cache_kib passed" << endl;
}
//
// Single-socket SMT host: logical 16, physical 8, smt ratio 2.
//
static void test_topology_smt_single() {
  const cpu_info::Topology t = cpu_info::topology_from(cpuinfo_smt_single());
  CHECK(t.logical_threads == 16);
  CHECK(t.physical_cores == 8);
  CHECK(t.sockets == 1);
  CHECK(t.smt_ratio == 2);
  CHECK(t.l2_per_core_kib == 512);
  CHECK(t.l3_total_kib == 0);
  CHECK(t.base_mhz == 2200.0f);
  CHECK(t.boost_mhz == 2791.0f);
  CHECK(t.model_name == "AMD Ryzen 7 3700X 8-Core Processor");
  cout << "test_topology_smt_single passed" << endl;
}
//
// Dual socket: the (physical id, core id) pairs keep the sockets apart, so
// physical cores is 16 rather than 8.
//
static void test_topology_smt_dual() {
  const cpu_info::Topology t = cpu_info::topology_from(cpuinfo_smt_dual());
  CHECK(t.logical_threads == 32);
  CHECK(t.physical_cores == 16);
  CHECK(t.sockets == 2);
  CHECK(t.smt_ratio == 2);
  cout << "test_topology_smt_dual passed" << endl;
}
//
// ARM fallback path, plus smt_ratio of 1 when siblings equals cpu cores.
//
static void test_topology_no_smt() {
  const cpu_info::Topology t = cpu_info::topology_from(cpuinfo_no_smt());
  CHECK(t.logical_threads == 8);
  CHECK(t.physical_cores == 8);
  CHECK(t.sockets == 1);
  CHECK(t.smt_ratio == 1);
  CHECK(t.l2_per_core_kib == 1024);
  CHECK(t.base_mhz == 1800.0f);
  CHECK(t.boost_mhz == 1800.0f);
  cout << "test_topology_no_smt passed" << endl;
}
//
// L3 arrives through the sysfs argument rather than the probe, so it is
// testable without a filesystem.
//
static void test_topology_l3_from_sysfs() {
  const cpu_info::Topology with =
      cpu_info::topology_from(cpuinfo_smt_single(), "32768K");
  CHECK(with.l3_total_kib == 32768);
  CHECK(with.physical_cores == 8);
  const cpu_info::Topology without =
      cpu_info::topology_from(cpuinfo_smt_single());
  CHECK(without.l3_total_kib == 0);
  cout << "test_topology_l3_from_sysfs passed" << endl;
}
//
// Empty and garbage input degrade to zeros without throwing. An empty socket
// set falls back to one socket, which is why sockets is 1 rather than 0.
//
static void test_topology_empty_and_garbage() {
  const cpu_info::Topology e = cpu_info::topology_from("");
  CHECK(e.logical_threads == 0);
  CHECK(e.physical_cores == 0);
  CHECK(e.sockets == 1);
  CHECK(e.smt_ratio == 1);
  CHECK(e.l2_per_core_kib == 0);
  CHECK(e.l3_total_kib == 0);
  CHECK(e.base_mhz == 0.0f);
  CHECK(e.boost_mhz == 0.0f);
  CHECK(e.model_name.empty());
  const cpu_info::Topology g = cpu_info::topology_from(
      "this is not cpuinfo\n!!!\ncache size : ??\nvendor : Auth\n");
  CHECK(g.logical_threads == 0);
  CHECK(g.physical_cores == 0);
  CHECK(g.l2_per_core_kib == 0);
  CHECK(g.model_name.empty());
  cout << "test_topology_empty_and_garbage passed" << endl;
}
//
// High CPU share on an SMT host: physical 8 discounted by a quarter to 6.
//
static void test_suggested_threads_discounted() {
  const cpu_info::Topology t = cpu_info::topology_from(cpuinfo_smt_single());
  CHECK(cpu_info::suggested_threads(t, 0.8f) == 6);
  cout << "test_suggested_threads_discounted passed" << endl;
}
//
// Zero share means the CPU carries no expert work, so no SMT discount applies.
//
static void test_suggested_threads_no_share() {
  const cpu_info::Topology t = cpu_info::topology_from(cpuinfo_smt_single());
  CHECK(cpu_info::suggested_threads(t, 0.0f) == 8);
  cout << "test_suggested_threads_no_share passed" << endl;
}
//
// smt_ratio of 1 must skip the discount even at a high share, so a host without
// SMT is not penalised for lacking it.
//
static void test_suggested_threads_smt_ratio_one() {
  const cpu_info::Topology t = cpu_info::topology_from(cpuinfo_no_smt());
  CHECK(cpu_info::suggested_threads(t, 0.8f) == 8);
  cout << "test_suggested_threads_smt_ratio_one passed" << endl;
}
//
// Unusable topology declines to advise, so the caller can leave the config alone.
//
static void test_suggested_threads_unusable() {
  const cpu_info::Topology t;  // every field zero
  CHECK(cpu_info::suggested_threads(t, 0.8f) == 0);
  CHECK(cpu_info::suggested_threads(t, 0.0f) == 0);
  cout << "test_suggested_threads_unusable passed" << endl;
}
//
// Small host: the quarter discount would give 3, which is floored to 4.
//
static void test_suggested_threads_floor() {
  cpu_info::Topology t;
  t.physical_cores = 4;
  t.logical_threads = 8;
  t.smt_ratio = 2;
  CHECK(cpu_info::suggested_threads(t, 0.8f) == 4);
  cout << "test_suggested_threads_floor passed" << endl;
}
//
// Wide host degrades as documented: 16 physical cores becomes 12.
//
static void test_suggested_threads_wide_host() {
  cpu_info::Topology t;
  t.physical_cores = 16;
  t.logical_threads = 32;
  t.smt_ratio = 2;
  CHECK(cpu_info::suggested_threads(t, 0.8f) == 12);
  cout << "test_suggested_threads_wide_host passed" << endl;
}
//
// A contradictory topology, more physical cores than logical threads, is clamped
// down to the logical count rather than over-subscribing.
//
static void test_suggested_threads_clamped_to_logical() {
  cpu_info::Topology t;
  t.physical_cores = 8;
  t.logical_threads = 4;
  t.smt_ratio = 2;
  CHECK(cpu_info::suggested_threads(t, 0.8f) == 4);
  cout << "test_suggested_threads_clamped_to_logical passed" << endl;
}
//
// A hand-set thread count survives apply(). This is the guard rail the whole
// feature rests on: the tuner must never clobber a value the user chose.
//
static void test_apply_keeps_hand_set_threads() {
  HaliConfig cfg;
  cfg.n_threads_ = 5;
  cfg.n_threads_batch_ = 5;
  model_tune::Recommendation rec;
  rec.n_threads = 6;
  rec.n_threads_batch = 6;
  const model_tune::ApplyResult res = model_tune::apply(cfg, rec);
  CHECK(cfg.n_threads_ == 5);
  CHECK(cfg.n_threads_batch_ == 5);
  CHECK(res.threads_applied == false);
  CHECK(res.threads_batch_applied == false);
  CHECK(res.threads_kept == 5);
  CHECK(res.threads_batch_kept == 5);
  cout << "test_apply_keeps_hand_set_threads passed" << endl;
}
//
// An unset thread count takes the recommendation.
//
static void test_apply_sets_unset_threads() {
  HaliConfig cfg;
  cfg.n_threads_ = 0;
  cfg.n_threads_batch_ = 0;
  model_tune::Recommendation rec;
  rec.n_threads = 6;
  rec.n_threads_batch = 6;
  const model_tune::ApplyResult res = model_tune::apply(cfg, rec);
  CHECK(cfg.n_threads_ == 6);
  CHECK(cfg.n_threads_batch_ == 6);
  CHECK(res.threads_applied == true);
  CHECK(res.threads_batch_applied == true);
  CHECK(res.threads_kept == 0);
  CHECK(res.threads_batch_kept == 0);
  cout << "test_apply_sets_unset_threads passed" << endl;
}
//
// No recommendation means nothing is written and nothing is claimed.
//
static void test_apply_no_recommendation() {
  HaliConfig cfg;
  cfg.n_threads_ = 0;
  cfg.n_threads_batch_ = 0;
  model_tune::Recommendation rec;  // n_threads stays 0
  const model_tune::ApplyResult res = model_tune::apply(cfg, rec);
  CHECK(cfg.n_threads_ == 0);
  CHECK(cfg.n_threads_batch_ == 0);
  CHECK(res.threads_applied == false);
  CHECK(res.threads_batch_applied == false);
  cout << "test_apply_no_recommendation passed" << endl;
}
//
// The report must distinguish a recommendation that was applied, one ignored
// because the user set a value, one filling an unset field, and no advice at all.
//
static void test_report_threads_lines() {
  model_tune::HardwareProfile hw;
  hw.topo = cpu_info::topology_from(cpuinfo_smt_single());
  const std::uint64_t vram = 8ULL * 1024 * 1024 * 1024;
  model_tune::Recommendation rec;
  rec.n_threads = 6;
  rec.n_threads_batch = 6;
  const string kept = model_tune::format_report("/model.gguf", vram, hw, rec, 5);
  CHECK(kept.find("threads:") != string::npos);
  CHECK(kept.find("kept your 5") != string::npos);
  const string unset = model_tune::format_report("/model.gguf", vram, hw, rec, 0);
  CHECK(unset.find("was unset") != string::npos);
  CHECK(unset.find("kept your") == string::npos);
  model_tune::Recommendation none;
  const string engine = model_tune::format_report("/model.gguf", vram, hw, none, 0);
  CHECK(engine.find("left to the engine") != string::npos);
  cout << "test_report_threads_lines passed" << endl;
}
void cpu_info_test() {
  test_parse_cache_kib();
  test_topology_smt_single();
  test_topology_smt_dual();
  test_topology_no_smt();
  test_topology_l3_from_sysfs();
  test_topology_empty_and_garbage();
  test_suggested_threads_discounted();
  test_suggested_threads_no_share();
  test_suggested_threads_smt_ratio_one();
  test_suggested_threads_unusable();
  test_suggested_threads_floor();
  test_suggested_threads_wide_host();
  test_suggested_threads_clamped_to_logical();
  test_apply_keeps_hand_set_threads();
  test_apply_sets_unset_threads();
  test_apply_no_recommendation();
  test_report_threads_lines();
}