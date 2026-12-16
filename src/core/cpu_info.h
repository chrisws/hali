// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// CPU topology probe and the thread-count heuristic built on top of it.
//
// The parse logic is deliberately pure: topology_from() is a function over a
// string, so it can be unit-tested with captured /proc/cpuinfo text even though
// the agent sandbox cannot read the live host. suggested_threads() is pure too.
// Only topology() touches the filesystem.
#ifndef CPU_INFO_H
#define CPU_INFO_H
#include <string>
namespace cpu_info {
//
// Hardware topology of the host, as far as /proc/cpuinfo and sysfs can tell us.
// All fields default to zero so a failed probe degrades to "no information"
// rather than to a bogus value.
//
struct Topology {
  int  logical_threads = 0;   // hardware threads (SMT siblings counted)
  int  physical_cores  = 0;   // distinct (physical id, core id) pairs
  int  sockets         = 0;
  int  smt_ratio       = 1;   // logical / physical, minimum 1
  int  l2_per_core_kib = 0;   // from "cache size", per core
  int  l3_total_kib    = 0;   // from sysfs index3, shared
  float base_mhz       = 0.0f; // lowest observed "cpu MHz"
  float boost_mhz      = 0.0f; // highest observed "cpu MHz"
  std::string model_name;
};
//
// Parses a sysfs/cpuinfo cache size into KiB. Accepts "512 KB", "32768K",
// "32M", "1G" and a bare number (assumed KiB). Returns 0 when unparseable.
//
int parse_cache_kib(const std::string &text);
//
// Pure parser: cpuinfo text plus the L3 size file contents (empty when the
// file is unavailable). Never throws; returns zeros for empty or garbage input.
//
Topology topology_from(const std::string &cpuinfo_text,
                       const std::string &l3_text = std::string());
//
// Probes the live host: /proc/cpuinfo and sysfs index3 for L3.
// Returns a zeroed Topology when the host cannot be read.
//
Topology topology();
//
// Suggested thread count for a MoE model given its CPU share.
//
// SMT siblings share one memory port and one L2, so a bandwidth-bound workload
// gains contention rather than throughput from them: cap at physical cores. A
// high CPU share means the router is doing real work on the CPU, so stay below
// physical cores as well. Returns 0 when the topology is unusable, so the
// caller can decline to set anything at all.
//
int suggested_threads(const Topology &topo, float cpu_share);
} // namespace cpu_info
#endif