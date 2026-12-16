// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "core/model_tune.h"
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>
#include "core/gpu_info.h"
#include "engine/engine.h"
#include "engine/engine_factory.h"
namespace model_tune {
//
// Derive the actual transformer layer count from tensor names.
// Tensors follow the pattern "blk.N.<name>" where N is the layer index.
// Returns max_index + 1, or 1 if no blk tensors are found.
//
static int count_layers(const std::vector<GgufTensorInfo> &tensors) {
  int max_layer = -1;
  for (const auto &t : tensors) {
    size_t pos = t.name.find("blk.");
    if (pos == std::string::npos) { continue; }
    size_t start = pos + 4; // after "blk."
    size_t end = t.name.find('.', start);
    if (end == std::string::npos) { continue; }
    int idx = std::stoi(t.name.substr(start, end - start));
    if (idx > max_layer) { max_layer = idx; }
  }
  return (max_layer >= 0) ? (max_layer + 1) : 1;
}
//
// Estimate the optimal CPU share from bandwidth ratio.
// When CPU BW >> upload BW, most misses should be computed on CPU.
//
static float estimate_cpu_share(const HardwareProfile &hw) {
  if (hw.upload_bw_gib <= 0.0f) { return 0.0f; }
  float ratio = hw.cpu_bw_gib / hw.upload_bw_gib;
  if (ratio > 2.0f) { return 0.9f; }
  if (ratio > 1.5f) { return 0.8f; }
  if (ratio > 1.0f) { return 0.6f; }
  return 0.3f;
}
//
// Compute the maximum MoE cache size in MiB that fits in available VRAM.
// Available = VRAM - non-expert weights - KV estimate.
//
static int max_cache_mib(std::uint64_t vram_bytes,
                         size_t non_expert_bytes,
                         size_t kv_estimate) {
  const size_t MiB = 1024 * 1024;
  if (vram_bytes <= non_expert_bytes + kv_estimate) { return 0; }
  size_t available = vram_bytes - non_expert_bytes - kv_estimate;
  size_t cache = available / MiB;
  // Round down to 64 MiB blocks
  const size_t block = 64;
  cache = (cache / block) * block;
  return (int)cache;
}
//
// Pure computation: tensors + VRAM + hardware -> recommendation (unit-testable).
//
Recommendation compute(const std::vector<GgufTensorInfo> &tensors,
                       std::uint64_t vram_bytes,
                       const HardwareProfile &hw) {
  Recommendation rec;
  size_t total_bytes = 0;
  size_t expert_bytes = 0;
  int expert_count = 0;
  for (const auto &t : tensors) {
    total_bytes += t.size;
    if (t.name.find("ffn_") != std::string::npos &&
        t.name.find("exps") != std::string::npos) {
      expert_bytes += t.size;
      expert_count++;
    }
  }
  size_t non_expert_bytes = total_bytes - expert_bytes;
  const size_t MiB = 1024 * 1024;
  const size_t GiB = 1024 * MiB;
  int layer_count = count_layers(tensors);
  // --- MoE cache: target 30% of expert bytes, capped by available VRAM ---
  if (expert_count > 0) {
    size_t target = (expert_bytes * 30) / 100;
    size_t kv_estimate = 2 * GiB; // rough estimate for 16k ctx
    int vram_cap = max_cache_mib(vram_bytes, non_expert_bytes, kv_estimate);
    size_t cache = std::min(target, (size_t)vram_cap * MiB);
    const size_t block = 64 * MiB;
    cache = (cache / block) * block;
    rec.moe_cache_mib = (int)(cache / MiB);
    rec.moe_cache_cpu_share = estimate_cpu_share(hw);
  }
  // --- GPU layers: budget against non-expert weights when MoE cache is active ---
  size_t kv_estimate = 2 * GiB;
  size_t weight_budget = (expert_count > 0) ? non_expert_bytes : total_bytes;
  size_t needed = weight_budget + (size_t)rec.moe_cache_mib * MiB + kv_estimate;
  if (needed <= vram_bytes) {
    rec.n_gpu_layers = 99;
    if (expert_count > 0) {
      rec.load_mode = 1; // MMAP
      if (total_bytes > vram_bytes) {
        rec.n_cpu_moe = layer_count;
        rec.lazy_mode = true;
      }
    }
  } else {
    rec.load_mode = 1; // MMAP
    rec.lazy_mode = true;
    rec.n_gpu_layers = 999;
  }
  // --- Context size: scale with remaining VRAM ---
  size_t gpu_weights = (size_t)((double)total_bytes * rec.n_gpu_layers / 99.0);
  size_t remaining = (vram_bytes > gpu_weights + (size_t)rec.moe_cache_mib * MiB)
                        ? (vram_bytes - gpu_weights - (size_t)rec.moe_cache_mib * MiB) : 0;
  if (remaining > 6 * GiB) {
    rec.n_ctx = 65536;
  } else if (remaining > 4 * GiB) {
    rec.n_ctx = 32768;
  } else if (remaining > 2 * GiB) {
    rec.n_ctx = 16384;
  } else {
    rec.n_ctx = 8192;
  }
  // --- MTP: enable for MoE models ---
  if (expert_count > 0) {
    rec.mtp_enabled = true;
    rec.mtp_adaptive = true;
  }
  // --- Load mode: MMAP when model exceeds VRAM ---
  if (total_bytes > vram_bytes) {
    rec.load_mode = 1; // MMAP
  }
  return rec;
}
//
// Apply a recommendation to the config.
//
void apply(HaliConfig &cfg, const Recommendation &rec) {
  cfg.n_gpu_layers_ = rec.n_gpu_layers;
  cfg.n_ctx_ = rec.n_ctx;
  cfg.n_cpu_moe_ = rec.n_cpu_moe;
  cfg.moe_cache_mib_ = rec.moe_cache_mib;
  cfg.moe_cache_cpu_share_ = rec.moe_cache_cpu_share;
  cfg.mtp_enabled_ = rec.mtp_enabled;
  cfg.mtp_adaptive_ = rec.mtp_adaptive;
  cfg.load_mode_ = rec.load_mode;
  if (rec.lazy_mode) { cfg.lazy_mode_ = 2; }
}
//
// Convenience: scan GGUF, compute, apply, print summary.
//
void tune(HaliConfig &cfg) {
  const auto &path = cfg.model_path_;
  auto tensors = engine_get_gguf_tensors(path);
  if (tensors.empty()) {
    std::fprintf(stderr, "tune: failed to open %s\n", path.c_str());
    return;
  }
  std::uint64_t vram = engine_detect_vram();
  if (vram == 0) {
    std::fprintf(stderr, "tune: no GPU detected\n");
    return;
  }
  HardwareProfile hw;
  hw.upload_bw_gib = gpu_info::upload_bandwidth_gib();
  hw.cpu_bw_gib = gpu_info::cpu_bandwidth_gib();
  const size_t MiB = 1024 * 1024;
  size_t total_bytes = 0;
  size_t expert_bytes = 0;
  int expert_count = 0;
  for (const auto &t : tensors) {
    total_bytes += t.size;
    if (t.name.find("ffn_") != std::string::npos &&
        t.name.find("exps") != std::string::npos) {
      expert_bytes += t.size;
      expert_count++;
    }
  }
  size_t non_expert_bytes = total_bytes - expert_bytes;
  std::printf("=== Hali model tune ===\n");
  std::printf("  Model:      %s\n", path.c_str());
  std::printf("  Total:      %zu MiB\n", total_bytes / MiB);
  std::printf("  Non-expert: %zu MiB\n", non_expert_bytes / MiB);
  std::printf("  Experts:    %zu MiB (%d tensors)\n", expert_bytes / MiB, expert_count);
  std::printf("  VRAM:       %zu MiB\n", vram / MiB);
  std::printf("  Upload BW:  %.1f GiB/s\n", hw.upload_bw_gib);
  std::printf("  CPU BW:     %.1f GiB/s\n", hw.cpu_bw_gib);
  Recommendation rec = compute(tensors, vram, hw);
  apply(cfg, rec);
  std::printf("=== Tuned settings ===\n");
  std::printf("  gpu_layers:  %d\n", cfg.n_gpu_layers_);
  std::printf("  n_ctx:       %d\n", cfg.n_ctx_);
  std::printf("  n_cpu_moe:   %d\n", cfg.n_cpu_moe_);
  std::printf("  moe_cache:   %d MiB (share %.2f)\n",
              cfg.moe_cache_mib_, cfg.moe_cache_cpu_share_);
  std::printf("  mtp:         %s (adaptive=%s)\n",
              cfg.mtp_enabled_ ? "on" : "off",
              cfg.mtp_adaptive_ ? "on" : "off");
  std::printf("  load_mode:   %s\n",
              cfg.load_mode_ == 1 ? "MMAP" : "AUTO");
  std::printf("  lazy_mode:   %s\n",
              cfg.lazy_mode_ == 2 ? "on" : (cfg.lazy_mode_ == 1 ? "auto" : "off"));
  std::printf("======================\n\n");
}
//
// Compute a runtime MoE tune report for the given model path.
// Returns a formatted report string. Empty string on failure.
//
std::string compute_runtime(const std::string &model_path) {
  if (model_path.empty()) {
    return "tune: no model path specified";
  }
  auto tensors = engine_get_gguf_tensors(model_path);
  if (tensors.empty()) {
    return "tune: failed to open " + model_path;
  }
  std::uint64_t vram = engine_detect_vram();
  if (vram == 0) {
    return "tune: no GPU detected";
  }
  HardwareProfile hw;
  hw.upload_bw_gib = gpu_info::upload_bandwidth_gib();
  hw.cpu_bw_gib = gpu_info::cpu_bandwidth_gib();
  const size_t MiB = 1024 * 1024;
  size_t total_bytes = 0;
  size_t expert_bytes = 0;
  int expert_count = 0;
  for (const auto &t : tensors) {
    total_bytes += t.size;
    if (t.name.find("ffn_") != std::string::npos &&
        t.name.find("exps") != std::string::npos) {
      expert_bytes += t.size;
      expert_count++;
    }
  }
  size_t non_expert_bytes = total_bytes - expert_bytes;
  Recommendation rec = compute(tensors, vram, hw);
  std::ostringstream oss;
  oss << "=== Hali model tune ===\n";
  oss << "  Model:      " << model_path << "\n";
  oss << "  Total:      " << (total_bytes / MiB) << " MiB\n";
  oss << "  Non-expert: " << (non_expert_bytes / MiB) << " MiB\n";
  oss << "  Experts:    " << (expert_bytes / MiB) << " MiB (" << expert_count << " tensors)\n";
  oss << "  VRAM:       " << (vram / MiB) << " MiB\n";
  oss << "  Upload BW:  " << hw.upload_bw_gib << " GiB/s\n";
  oss << "  CPU BW:     " << hw.cpu_bw_gib << " GiB/s\n";
  oss << "=== Tuned settings ===\n";
  oss << "  gpu_layers:  " << rec.n_gpu_layers << "\n";
  oss << "  n_ctx:       " << rec.n_ctx << "\n";
  oss << "  n_cpu_moe:   " << rec.n_cpu_moe << "\n";
  oss << "  moe_cache:   " << rec.moe_cache_mib << " MiB (share " << rec.moe_cache_cpu_share << ")\n";
  oss << "  mtp:         " << (rec.mtp_enabled ? "on" : "off")
      << " (adaptive=" << (rec.mtp_adaptive ? "on" : "off") << ")\n";
  oss << "  load_mode:   " << (rec.load_mode == 1 ? "MMAP" : "AUTO") << "\n";
  oss << "  lazy_mode:   " << (rec.lazy_mode ? "on" : "off") << "\n";
  oss << "======================";
  return oss.str();
}
//
// Pre-flight: attempt to load the model with current config settings.
// Returns true if the model loaded (engine is destroyed on success).
// Returns false and prints the error if loading failed.
//
bool preflight(HaliConfig &cfg) {
  auto engine = create_engine();
  ModelLoad load;
  load.model_path = cfg.model_path_;
  load.n_ctx = cfg.n_ctx_;
  load.n_batch = cfg.n_batch_;
  load.n_ubatch = cfg.n_ubatch_;
  load.n_gpu_layers = cfg.n_gpu_layers_;
  load.n_threads = cfg.n_threads_;
  load.n_threads_batch = cfg.n_threads_batch_;
  load.log_level = cfg.log_level_;
  load.offload_kqv = cfg.offload_kqv_;
  load.load_mode = cfg.load_mode_;
  load.lazy_mode = cfg.lazy_mode_;
  load.moe_cache_size = (size_t)cfg.moe_cache_mib_ * 1024 * 1024;
  load.moe_cache_cpu_share = cfg.moe_cache_cpu_share_;
  load.kv_cache_preset = cfg.kv_preset_;
  load.mtp_enabled = cfg.mtp_enabled_;
  load.mtp_n_max = cfg.mtp_n_max_;
  load.mtp_n_min = cfg.mtp_n_min_;
  load.mtp_p_min = cfg.mtp_p_min_;
  load.mtp_pos_threshold = cfg.mtp_pos_threshold_;
  load.mtp_adaptive = cfg.mtp_adaptive_;
  load.suffix_enabled = cfg.suffix_enabled_;
  load.suffix_ngram = cfg.suffix_ngram_;
  load.suffix_max_draft = cfg.suffix_max_draft_;
  if (!engine->load_model(load)) {
    std::fprintf(stderr, "\n\033[1;31mHali: model pre-flight failed:\033[0m %s\n",
                 engine->last_error());
    std::fprintf(stderr, "Reduce gpu_layers, n_ctx, or moe_cache to fit available memory.\n\n");
    return false;
  }
  engine.reset();
  return true;
}
} // namespace model_tune