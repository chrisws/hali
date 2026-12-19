// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
#ifndef MODEL_TUNE_H
#define MODEL_TUNE_H
#include <cstddef>
#include <functional>
#include <string>
#include <vector>
#include "engine/engine.h"
#include "core/config.h"
#include "core/cpu_info.h"
namespace model_tune {
//
// Hardware characteristics used for MoE cache prediction.
//
// Topology rides along with the bandwidth figures so compute() stays a pure
// function: the caller probes the host once and passes the result in, rather
// than compute() reaching for /proc itself. An empty Topology means "unknown",
// which yields no thread recommendation at all.
//
struct HardwareProfile {
  float  upload_bw_gib = 10.0f;      // PCIe host-to-GPU bandwidth
  float  cpu_bw_gib = 25.0f;         // CPU system-memory bandwidth
  bool   measured = false;           // figures came from a real probe, not defaults
  // Compute buffers absent from the weight total. Non-zero is an explicit
  // override; zero derives the reserve from VRAM, because compute buffers grow
  // with the context and batch we choose and a fixed guess is wrong in a
  // cliff-shaped way: too small and full offload is silently abandoned.
  size_t compute_reserve_mib = 0;
  cpu_info::Topology topo;           // CPU topology for thread-count derivation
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
  // Diagnostics: reported by tune(), never applied to the config.
  size_t expert_bytes = 0;
  size_t non_expert_bytes = 0;
  int   layer_count = 0;
  size_t kv_bytes = 0;
  bool  all_experts_fit = false;  // experts fit on device: cache not needed
  // Thread-count derivation. 0 means "no recommendation", so apply() leaves the
  // config alone and the engine keeps using hardware_concurrency().
  int   n_threads       = 0;
  int   n_threads_batch = 0;
  // Batch sizing, derived from the headroom left after weights, cache, KV and
  // reserve. 0 means "no advice", so apply() leaves the config alone.
  int   n_batch  = 0;
  int   n_ubatch = 0;
};
//
// What apply() actually changed.
//
// Thread fields are written only when the config value is 0, so a value the user
// set by hand is never clobbered. The kept values are reported back so the UI can
// say "kept your 5" rather than implying the tuner chose it. This is returned
// rather than stored on Recommendation because apply() takes it by const
// reference and cannot record a mutation on a const object.
//
struct ApplyResult {
  bool threads_applied       = false;
  bool threads_batch_applied = false;
  int  threads_kept          = 0;  // hand-set n_threads_ left untouched
  int  threads_batch_kept    = 0;  // hand-set n_threads_batch_ left untouched
};
//
// Progress callback for tune_staged(): invoked as (step, total, message)
// before each stage completes its work.
//
using ProgressFn = std::function<void(int step, int total, const std::string &msg)>;
//
// Number of progress stages reported by tune_staged().
//
int stage_count();
//
// Pure computation: tensors + VRAM + hardware -> recommendation (unit-testable).
//
Recommendation compute(const std::vector<GgufTensorInfo> &tensors,
                       std::uint64_t vram_bytes,
                       const HardwareProfile &hw = {},
                       KVCachePreset preset = KVCachePreset::Compact);
//
// Apply a recommendation to the config.
//
ApplyResult apply(HaliConfig &cfg, const Recommendation &rec);
//
// Staged pipeline: scan, compute, apply, pre-flight. Reports progress stage by
// stage so a caller can drive a popup. Returns false when the model or GPU
// cannot be used, or when *aborted was set by the caller mid-run. Fills *error
// with a human-readable reason on failure, and *report with the summary the
// settings were derived from, so the UI shows exactly what was applied instead
// of a second, independent derivation that can disagree with it.
//
bool tune_staged(HaliConfig &cfg, const ProgressFn &on_progress,
                 bool *aborted = nullptr, std::string *error = nullptr,
                 std::string *report = nullptr);
//
// Compute a runtime MoE tune report for the given model path. Read-only: it
// applies nothing and saves nothing, so it is safe to use as a preview. Pass the
// preset the tuner uses, otherwise the preview disagrees with apply(). Empty
// string on failure.
//
std::string compute_runtime(const std::string &model_path,
                            KVCachePreset preset = KVCachePreset::Compact,
                            int current_threads = 0);
//
// Pure formatter: builds a multi-line report string from the scan results.
// No console output; the caller decides how to render the lines.
//
std::string format_report(const std::string &path, std::uint64_t vram,
                          const HardwareProfile &hw,
                          const Recommendation &rec,
                          int current_threads = 0);
//
// Pre-flight: attempt to load the model with current config settings.
// Returns true if the model loaded (engine is destroyed on success).
// Returns false and fills *error with a human-readable reason.
//
bool preflight(HaliConfig &cfg, std::string *error = nullptr);
} // namespace model_tune
#endif