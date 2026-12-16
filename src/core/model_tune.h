// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#ifndef MODEL_TUNE_H
#define MODEL_TUNE_H
#include <cstddef>
#include <vector>
#include "engine/engine.h"
#include "core/config.h"
namespace model_tune {
//
// Hardware characteristics used for MoE cache prediction.
//
struct HardwareProfile {
  float upload_bw_gib = 10.0f;  // PCIe host-to-GPU bandwidth
  float cpu_bw_gib = 25.0f;     // CPU system-memory bandwidth
};
struct Recommendation {
  int   n_gpu_layers  = 99;
  int   n_ctx         = 16384;
  int   n_cpu_moe     = 0;
  int   moe_cache_mib = 0;
  float moe_cache_cpu_share = 0.0f;
  bool  mtp_enabled   = true;
  bool  mtp_adaptive  = true;
  int   load_mode     = -1;
  bool  lazy_mode     = false;
};
// Pure computation: tensors + VRAM + hardware -> recommendation (unit-testable).
Recommendation compute(const std::vector<GgufTensorInfo> &tensors,
                       std::uint64_t vram_bytes,
                       const HardwareProfile &hw = {});
// Apply a recommendation to the config.
void apply(HaliConfig &cfg, const Recommendation &rec);
// Convenience: scan GGUF, compute, apply, print summary.
void tune(HaliConfig &cfg);
// Compute a runtime MoE tune report for the given model path.
// Returns a formatted report string. Empty string on failure.
std::string compute_runtime(const std::string &model_path);
// Pre-flight: attempt to load the model with current config settings.
// Returns true if the model loaded (engine is destroyed on success).
// Returns false and prints the error if loading failed.
bool preflight(HaliConfig &cfg);
} // namespace model_tune
#endif