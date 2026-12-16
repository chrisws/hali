// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "gpu_info.h"
#include <algorithm>
#include <cstddef>
namespace gpu_info {
  namespace {
    // Override slot: 0 means "not set, use ggml backend query".
    // Set by set_vram_bytes() when an external engine (e.g. Basalt)
    // provides its own VRAM figure via the process protocol.
    static uint64_t s_vram_override = 0;
    static float s_upload_bw_override = 0.0f;
    static float s_cpu_bw_override = 0.0f;
  } // namespace
  void set_vram_bytes(uint64_t bytes) {
    s_vram_override = bytes;
  }
  uint64_t vram_bytes() {
    return s_vram_override;
  }
  int kv_restart_threshold() {
    uint64_t vram = vram_bytes();
    if (vram == 0) {
      return 75;  // CPU-only fallback
    }
    double gb = static_cast<double>(vram) / (1024.0 * 1024.0 * 1024.0);
    // 8 GB -> 75, 16 GB -> 85, 32 GB -> 90, cap at 92
    int threshold = 75 + static_cast<int>((gb - 8.0) * 2.5);
    return std::clamp(threshold, 75, 92);
  }
  float upload_bandwidth_gib() {
    if (s_upload_bw_override > 0.0f) { return s_upload_bw_override; }
    return 10.0f;  // PCIe 4.0 x16 practical
  }
  float cpu_bandwidth_gib() {
    if (s_cpu_bw_override > 0.0f) { return s_cpu_bw_override; }
    return 25.0f;  // modern multi-channel DDR4/DDR5
  }
  void set_upload_bandwidth(float gib) {
    s_upload_bw_override = gib;
  }
  void set_cpu_bandwidth(float gib) {
    s_cpu_bw_override = gib;
  }
  bool has_upload_override() {
    return s_upload_bw_override > 0.0f;
  }
  bool has_cpu_override() {
    return s_cpu_bw_override > 0.0f;
  }
} // namespace gpu_info