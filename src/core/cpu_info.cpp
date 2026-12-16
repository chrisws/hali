// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "core/cpu_info.h"
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <utility>
namespace cpu_info {
namespace {
//
// Trims ASCII whitespace from both ends. /proc/cpuinfo pads keys with tabs
// ("cpu MHz\t\t: 2200.000"), so trimming the key is what lets a literal like
// "cpu MHz" match.
//
static std::string trim(const std::string &s) {
  const size_t begin = s.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return std::string();
  }
  const size_t end = s.find_last_not_of(" \t\r\n");
  return s.substr(begin, end - begin + 1);
}
//
// Splits "key : value" into trimmed key and value. Returns false when the line
// carries no colon, which is how flag and power-management lines are skipped.
//
static bool split_field(const std::string &line, std::string &key,
                        std::string &value) {
  const size_t colon = line.find(':');
  if (colon == std::string::npos) {
    return false;
  }
  key = trim(line.substr(0, colon));
  value = trim(line.substr(colon + 1));
  return true;
}
//
// Reads a whole file. Returns an empty string when the file is absent, the
// normal case for sysfs on non-Linux hosts, and for a sandbox with no /proc.
//
static std::string read_text_file(const std::string &path) {
  std::ifstream in(path);
  if (!in) {
    return std::string();
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
} // namespace
//
// Parses a cache size into KiB. A bare number is assumed to be KiB; anything
// with an unrecognised unit is treated as bytes.
//
int parse_cache_kib(const std::string &text) {
  const std::string t = trim(text);
  if (t.empty()) {
    return 0;
  }
  size_t digits = 0;
  while (digits < t.size() && t[digits] >= '0' && t[digits] <= '9') {
    digits++;
  }
  if (digits == 0) {
    return 0;
  }
  const long value = std::atol(t.substr(0, digits).c_str());
  const std::string unit = trim(t.substr(digits));
  if (unit.empty()) {
    return static_cast<int>(value);
  }
  const unsigned char head = static_cast<unsigned char>(unit[0]);
  switch (std::toupper(head)) {
    case 'K':
      return static_cast<int>(value);
    case 'M':
      return static_cast<int>(value * 1024);
    case 'G':
      return static_cast<int>(value * 1024 * 1024);
    default:
      return static_cast<int>(value / 1024);
  }
}
//
// Pure parse of cpuinfo text. physical_cores counts distinct (physical id,
// core id) pairs; when a host reports neither (typical on ARM) it falls back to
// cpu cores * sockets. Never throws, and returns zeros for unusable input.
//
Topology topology_from(const std::string &cpuinfo_text,
                       const std::string &l3_text) {
  Topology topo;
  std::set<std::pair<int, int>> core_pairs;
  std::set<int> socket_ids;
  int current_socket = 0;
  int logical = 0;
  int cpu_cores = 0;
  int siblings = 0;
  int l2_kib = 0;
  float min_mhz = 0.0f;
  float max_mhz = 0.0f;
  std::istringstream in(cpuinfo_text);
  std::string line;
  while (std::getline(in, line)) {
    std::string key;
    std::string value;
    if (!split_field(line, key, value)) {
      continue;
    }
    if (key == "processor") {
      logical++;
    } else if (key == "physical id") {
      current_socket = std::atoi(value.c_str());
      socket_ids.insert(current_socket);
    } else if (key == "core id") {
      core_pairs.insert(std::make_pair(current_socket, std::atoi(value.c_str())));
    } else if (key == "cpu cores") {
      cpu_cores = std::atoi(value.c_str());
    } else if (key == "siblings") {
      siblings = std::atoi(value.c_str());
    } else if (key == "cache size") {
      if (l2_kib == 0) {
        l2_kib = parse_cache_kib(value);
      }
    } else if (key == "cpu MHz") {
      const float mhz = static_cast<float>(std::atof(value.c_str()));
      if (mhz > 0.0f) {
        if (min_mhz <= 0.0f || mhz < min_mhz) {
          min_mhz = mhz;
        }
        if (mhz > max_mhz) {
          max_mhz = mhz;
        }
      }
    } else if (key == "model name") {
      if (topo.model_name.empty()) {
        topo.model_name = value;
      }
    }
  }
  topo.logical_threads = (logical > 0) ? logical : siblings;
  if (!core_pairs.empty()) {
    topo.physical_cores = static_cast<int>(core_pairs.size());
  } else if (cpu_cores > 0) {
    const int sock = socket_ids.empty() ? 1 : static_cast<int>(socket_ids.size());
    topo.physical_cores = cpu_cores * sock;
  }
  topo.sockets = socket_ids.empty() ? 1 : static_cast<int>(socket_ids.size());
  if (topo.physical_cores > 0 && topo.logical_threads > 0) {
    const int ratio = topo.logical_threads / topo.physical_cores;
    topo.smt_ratio = (ratio > 1) ? ratio : 1;
  }
  topo.l2_per_core_kib = l2_kib;
  topo.l3_total_kib = parse_cache_kib(l3_text);
  topo.base_mhz = min_mhz;
  topo.boost_mhz = max_mhz;
  return topo;
}
//
// Probes the live host. L3 lives in sysfs because cpuinfo only reports the
// per-core L2; an unreadable path simply leaves l3_total_kib at zero.
//
Topology topology() {
  const std::string cpuinfo = read_text_file("/proc/cpuinfo");
  const std::string l3 =
      read_text_file("/sys/devices/system/cpu/cpu0/cache/index3/size");
  return topology_from(cpuinfo, l3);
}
//
// Thread-count heuristic. Derives from topology rather than a fitted constant,
// because the measured evidence is only two points (16 logical threads slow,
// 5 hand-set good) and cannot justify a sharp optimum.
//
// SMT siblings share one memory port and one L2, so a bandwidth-bound workload
// gains contention rather than throughput from them: cap at physical cores. When
// the CPU also carries a share of the experts, back off a further quarter
// because MoE router parallelism is bounded by top-k experts per token and the
// reduction barrier grows while bandwidth gain does not.
//
int suggested_threads(const Topology &topo, float cpu_share) {
  const int physical = topo.physical_cores;
  if (physical <= 0) {
    return 0;  // no usable topology: decline to set anything
  }
  int threads = physical;
  if (topo.smt_ratio > 1 && cpu_share > 0.0f) {
    const int reduced = (physical * 3) / 4;
    threads = (reduced < 4) ? 4 : reduced;
  }
  const int logical =
      (topo.logical_threads > 0) ? topo.logical_threads : physical;
  if (threads > logical) {
    threads = logical;
  }
  if (threads < 1) {
    threads = 1;
  }
  return threads;
}
} // namespace cpu_info