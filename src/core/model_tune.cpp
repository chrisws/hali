// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

#include "core/model_tune.h"
#include "core/cpu_info.h"
#include "core/gpu_info.h"
#include "core/moe_layout.h"
#include "engine/engine.h"
#include "engine/engine_factory.h"

namespace model_tune {
// ── Tuning constants ───────────────────────────────────────────────────────
constexpr size_t kMiB = 1024 * 1024;
constexpr size_t kCacheBlockMiB = 64;
constexpr size_t kCacheBlockBytes = kCacheBlockMiB * kMiB;
// Target fraction of expert bytes held in the device cache.
constexpr int kCacheTargetPct = 30;
//
// KV elements per layer per token: 8 KV heads x 128 head dim, the common GQA
// shape for Qwen/Llama-class models. This is an estimate - preflight() is the
// authority on whether the result actually fits.
//
constexpr size_t kKvDim = 1024;
// Candidate contexts, scanned from the largest downwards.
constexpr int kCtxCandidates[] = {8192, 16384, 32768, 65536, 131072};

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
// Bytes per element for a KV preset, including block-scale overhead.
//
static double kv_bytes_per_elem(KVCachePreset preset) {
  switch (preset) {
    case KVCachePreset::F16:
      return 2.0;
    case KVCachePreset::Balanced:
      return 1.06;  // Q8_0: one byte per element plus block scale
    case KVCachePreset::Compact:
      return 0.56;  // Q4_0: half a byte per element plus block scale
  }
  return 1.0;
}

//
// K + V bytes for layer_count layers at n_ctx tokens.
//
static size_t kv_estimate(size_t layer_count, int n_ctx, KVCachePreset preset) {
  if (layer_count == 0 || n_ctx <= 0) {
    return 0;
  }
  const double per_layer_token =
      2.0 * static_cast<double>(kKvDim) * kv_bytes_per_elem(preset);
  return static_cast<size_t>(
      static_cast<double>(layer_count) * n_ctx * per_layer_token);
}

//
// Bytes still available for the MoE cache: VRAM minus the weights that must
// be resident, the compute reserve and the KV cache.
//
static size_t headroom(std::uint64_t vram_bytes, size_t resident,
                       size_t reserve, size_t kv) {
  const size_t used = resident + reserve + kv;
  if (vram_bytes <= used) {
    return 0;
  }
  return static_cast<size_t>(vram_bytes) - used;
}

//
// Largest candidate context whose KV still fits beside the resident weights,
// the cache and the reserve. Returns the smallest candidate when nothing fits;
// preflight() reports the failure in that case.
//
static int pick_ctx(std::uint64_t vram_bytes, size_t resident,
                    size_t cache_bytes, size_t reserve, size_t layer_count,
                    KVCachePreset preset) {
  const int n = static_cast<int>(sizeof(kCtxCandidates) / sizeof(kCtxCandidates[0]));
  for (int i = n - 1; i >= 0; i--) {
    const int ctx = kCtxCandidates[i];
    const size_t kv = kv_estimate(layer_count, ctx, preset);
    // The cache competes with KV for the same device room, so it has to be
    // counted here. Dropping the parameter let the tuner choose a context the
    // cache cannot coexist with, which then shrank the cache again on the
    // second pass and settled at a larger n_ctx than the memory allows.
    if (kv <= headroom(vram_bytes, resident + cache_bytes, reserve, kv)) {
      return ctx;
    }
  }
  return kCtxCandidates[0];
}

//
// Cache size in MiB: the target fraction of expert bytes, capped by the room
// left on the device and floored to 64 MiB blocks (llama.cpp's allocation unit).
//
static int cache_mib_for(size_t expert_bytes, size_t room) {
  const size_t target = (expert_bytes * kCacheTargetPct) / 100;
  const size_t cap = (room / kCacheBlockBytes) * kCacheBlockBytes;
  const size_t cache = std::min(target, cap);
  return static_cast<int>((cache / kCacheBlockBytes) * kCacheBlockMiB);
}

//
// Compute reserve in MiB: buffers absent from the weight total (activations,
// logits, cuBLAS workspace, CUDA graph pools). They grow with the context and
// batch we choose, and larger cards run larger contexts, so the reserve scales
// with VRAM rather than sitting at a fixed guess. Clamped so a small card keeps
// a floor and a large one does not hoard. On a 16 GiB card this lands on the
// 512 MiB the tuner used before, so dense paths are unchanged.
//
static size_t reserve_mib(std::uint64_t vram_bytes) {
  const size_t vram_mib = static_cast<size_t>(vram_bytes / kMiB);
  return std::clamp(vram_mib / 32, size_t(256), size_t(1024));
}

//
// Logical and physical batch from the headroom fraction left after weights,
// cache, KV and reserve. Upstream defaults are 2048/512; hali's config default
// of 512 is four times smaller on the logical batch, which costs scheduler
// round-trips on long prompts because llama_sb.cpp chunks by llama_n_batch().
// A heuristic only - preflight() is the authority on whether it fits.
//
static void pick_batch(size_t room, std::uint64_t vram_bytes, int &n_batch,
                       int &n_ubatch) {
  if (vram_bytes == 0) {
    n_batch = 512;
    n_ubatch = 512;
    return;
  }
  const double frac =
      static_cast<double>(room) / static_cast<double>(vram_bytes);
  if (frac >= 0.25) {
    n_batch = 2048;
    n_ubatch = 1024;
  } else if (frac >= 0.10) {
    n_batch = 1024;
    n_ubatch = 512;
  } else {
    n_batch = 512;
    n_ubatch = 512;
  }
}

//
// CPU share from the bandwidth ratio, chosen from a conservative ladder.
//
// The previous version returned 0.9 for any ratio above 2.0. moe-cache-tune.py
// measures the real curve and prefers the lowest share within 5% of the best,
// which lands much lower because every non-zero share pays a fixed per-token
// split cost. Without a probe we take the middle rung rather than the maximum,
// and never pay the cost when the CPU is not faster than the upload path.
//
static float cpu_share_for_ratio(float ratio) {
  constexpr float kLadder[] = {0.0f, 0.5f, 0.8f};
  if (ratio <= 0.0f) {
    return kLadder[0];
  }
  if (ratio > 2.0f) {
    return kLadder[2];
  }
  if (ratio > 1.0f) {
    return kLadder[1];
  }
  return kLadder[0];
}

//
// Pure computation: tensors + VRAM + hardware -> recommendation (unit-testable).
//
Recommendation compute(const std::vector<GgufTensorInfo> &tensors,
                       std::uint64_t vram_bytes,
                       const HardwareProfile &hw,
                       KVCachePreset preset) {
  Recommendation rec;
  size_t total_bytes = 0;
  size_t expert_bytes = 0;
  int expert_count = 0;
  for (const auto &t : tensors) {
    total_bytes += t.size;
    if (moe_layout::is_expert(t.name)) {
      expert_bytes += t.size;
      expert_count++;
    }
  }
  const size_t non_expert_bytes = total_bytes - expert_bytes;
  const int layer_count = count_layers(tensors);
  const size_t reserve = (hw.compute_reserve_mib > 0)
                             ? hw.compute_reserve_mib * kMiB
                             : reserve_mib(vram_bytes) * kMiB;
  rec.expert_bytes = expert_bytes;
  rec.non_expert_bytes = non_expert_bytes;
  rec.layer_count = layer_count;
  // Scenario A: the experts sit in host memory behind the cache, so only the
  // non-expert weights are resident on the device.
  const size_t resident_cached =
      (expert_count > 0) ? non_expert_bytes : total_bytes;
  const size_t room0 = headroom(vram_bytes, resident_cached, reserve,
                                kv_estimate(layer_count, 16384, preset));
  // Scenario B: every expert fits on the device, so no cache is needed and the
  // whole model is resident. moe-cache-tune.py makes the same call.
  const bool all_fit = (expert_count > 0) && expert_bytes <= room0;
  const size_t resident = all_fit ? total_bytes : resident_cached;
  // The cache depends on the room left for KV, and KV depends on the context we
  // can afford, so settle both over two passes from a provisional context.
  int cache_mib = all_fit ? 0 : cache_mib_for(expert_bytes, room0);
  const size_t cache_bytes0 = static_cast<size_t>(cache_mib) * kMiB;
  const int ctx = pick_ctx(vram_bytes, resident, cache_bytes0, reserve,
                           layer_count, preset);
  const size_t room1 = headroom(vram_bytes, resident, reserve,
                                kv_estimate(layer_count, ctx, preset));
  cache_mib = all_fit ? 0 : cache_mib_for(expert_bytes, room1);
  const size_t kv = kv_estimate(layer_count, ctx, preset);
  rec.moe_cache_mib = cache_mib;
  rec.n_ctx = ctx;
  rec.kv_bytes = kv;
  rec.all_experts_fit = all_fit;
  if (expert_count > 0 && !all_fit) {
    const float ratio = (hw.upload_bw_gib > 0.0f)
                            ? (hw.cpu_bw_gib / hw.upload_bw_gib) : 0.0f;
    rec.moe_cache_cpu_share = cpu_share_for_ratio(ratio);
  }
  // Thread count, derived from CPU topology. This has to follow the share above
  // because the share gates the SMT discount. An empty Topology yields 0, so
  // apply() leaves n_threads_ alone and the engine keeps its own default.
  rec.n_threads = cpu_info::suggested_threads(hw.topo, rec.moe_cache_cpu_share);
  rec.n_threads_batch = rec.n_threads;
  // GPU layers and load mode. The cache is capped by the room left after the
  // resident weights, the reserve and KV, so this branch is reached whenever
  // the cached layout fits; the sentinel only applies to dense models.
  const size_t needed = resident + cache_mib * kMiB + kv + reserve;
  if (needed <= vram_bytes) {
    rec.n_gpu_layers = 99;
    if (expert_count > 0) {
      rec.load_mode = 1; // MMAP
    }
    if (total_bytes > vram_bytes) {
      rec.lazy_mode = true;
    }
  } else {
    rec.load_mode = 1; // MMAP
    rec.lazy_mode = true;
    rec.n_gpu_layers = 999;
  }
  // MTP: enable for MoE models.
  if (expert_count > 0) {
    rec.mtp_enabled = true;
    rec.mtp_adaptive = true;
  }
  // n_cpu_moe stays 0: the engine only logs it, the buffer-type override that
  // puts experts in host memory is driven by moe_cache_size alone.
  // Batch sizing reads the room left once weights, cache, KV and reserve are all
  // charged, so it cannot over-commit against a context already chosen.
  pick_batch(headroom(vram_bytes, resident, cache_mib * kMiB, kv), vram_bytes,
             rec.n_batch, rec.n_ubatch);
  return rec;
}
//
// Apply a recommendation to the config.
//
ApplyResult apply(HaliConfig &cfg, const Recommendation &rec) {
  ApplyResult result;
  cfg.n_gpu_layers_ = rec.n_gpu_layers;
  cfg.n_ctx_ = rec.n_ctx;
  cfg.n_cpu_moe_ = rec.n_cpu_moe;
  cfg.moe_cache_mib_ = rec.moe_cache_mib;
  cfg.moe_cache_cpu_share_ = rec.moe_cache_cpu_share;
  cfg.mtp_enabled_ = rec.mtp_enabled;
  cfg.mtp_adaptive_ = rec.mtp_adaptive;
  cfg.load_mode_ = rec.load_mode;
  if (rec.lazy_mode) { cfg.lazy_mode_ = 2; }
  // Batch is written unconditionally, like n_ctx_ and n_gpu_layers_: a stale
  // batch size is a performance loss, not a hand choice worth protecting.
  if (rec.n_batch > 0) { cfg.n_batch_ = rec.n_batch; }
  if (rec.n_ubatch > 0) { cfg.n_ubatch_ = rec.n_ubatch; }
  // Guard rail: threads are written only while unset, so a value chosen by hand
  // survives every tune run. Zero on the recommendation means "no advice", which
  // leaves the engine on its own hardware_concurrency() default.
  if (rec.n_threads > 0) {
    if (cfg.n_threads_ == 0) {
      cfg.n_threads_ = rec.n_threads;
      result.threads_applied = true;
    } else {
      result.threads_kept = cfg.n_threads_;
    }
  }
  if (rec.n_threads_batch > 0) {
    if (cfg.n_threads_batch_ == 0) {
      cfg.n_threads_batch_ = rec.n_threads_batch;
      result.threads_batch_applied = true;
    } else {
      result.threads_batch_kept = cfg.n_threads_batch_;
    }
  }
  return result;
}

// Stage names reported by tune_staged(), indexed step - 1.
static const char * kStageNames[] = {
  "Reading model tensors",
  "Probing GPU and bandwidth",
  "Computing recommendation",
  "Applying settings",
  "Pre-flight load",
};

//
// Scans the model and collects everything the tuner needs. Returns false when
// the model cannot be opened or no GPU is present.
//
static bool gather(const std::string &path,
                   std::vector<GgufTensorInfo> &tensors,
                   std::uint64_t &vram,
                   HardwareProfile &hw) {
  tensors = engine_get_gguf_tensors(path);
  if (tensors.empty()) {
    return false;
  }
  vram = engine_detect_vram();
  if (vram == 0) {
    return false;
  }
  hw.upload_bw_gib = gpu_info::upload_bandwidth_gib();
  hw.cpu_bw_gib = gpu_info::cpu_bandwidth_gib();
  hw.measured = gpu_info::has_upload_override() || gpu_info::has_cpu_override();
  // Probed once here, at the I/O boundary, so compute() stays pure. An empty
  // result on a host with no readable /proc simply yields no thread advice.
  hw.topo = cpu_info::topology();
  return true;
}

//
// Records probed bandwidth in the config so later runs stop guessing.
//
static void persist_measured(HaliConfig &cfg, const HardwareProfile &hw) {
  if (!hw.measured) {
    return;
  }
  cfg.hw_upload_bw_ = hw.upload_bw_gib;
  cfg.hw_cpu_bw_ = hw.cpu_bw_gib;
  cfg.hw_measured_ = true;
}

//
// Number of progress stages reported by tune_staged().
//
int stage_count() {
  return static_cast<int>(sizeof(kStageNames) / sizeof(kStageNames[0]));
}

//
// Staged pipeline: scan, compute, apply, pre-flight. Reports progress stage by
// stage so a caller can drive a popup. Prints nothing; the caller renders the
// outcome. Fills *error with a human-readable reason on failure.
//
bool tune_staged(HaliConfig &cfg, const ProgressFn &on_progress,
                 bool *aborted, std::string *error, std::string *report_out) {
  const int total = stage_count();
  auto report = [&](int step) {
    if (on_progress) {
      on_progress(step, total, kStageNames[step - 1]);
    }
  };
  auto stop = [&]() {
    return (aborted != nullptr) && *aborted;
  };
  const auto &path = cfg.model_path_;
  std::vector<GgufTensorInfo> tensors;
  std::uint64_t vram = 0;
  HardwareProfile hw;
  report(1);
  if (!gather(path, tensors, vram, hw)) {
    if (error != nullptr) {
      *error = "cannot use " + path + " (model or GPU unavailable)";
    }
    return false;
  }
  if (stop()) {
    return false;
  }
  report(2);
  const Recommendation rec = compute(tensors, vram, hw, cfg.kv_preset_);
  if (stop()) {
    return false;
  }
  report(3);
  // Threads are written only while unset, so the summary must describe the value
  // the config held *before* apply(), not the one it holds afterwards.
  const int threads_before = cfg.n_threads_;
  apply(cfg, rec);
  persist_measured(cfg, hw);
  if (stop()) {
    return false;
  }
  report(4);
  std::string preflight_error;
  if (!preflight(cfg, &preflight_error)) {
    if (error != nullptr) {
      *error = preflight_error;
    }
    return false;
  }
  if (stop()) {
    return false;
  }
  report(5);
  if (report_out != nullptr) {
    *report_out = format_report(path, vram, hw, rec, threads_before);
  }
  return true;
}

//
// Threads line for the report. Distinguishes a recommendation that was applied
// from one ignored because the user set the value by hand. current_threads is
// the config value from before apply(), so 0 means "was unset".
//
static std::string threads_line(int recommended, int current) {
  if (recommended <= 0) {
    return "left to the engine";
  }
  if (current == recommended) {
    return std::to_string(recommended);
  }
  std::ostringstream oss;
  oss << recommended << " recommended";
  if (current > 0) {
    oss << " (kept your " << current << ")";
  } else {
    oss << " (was unset)";
  }
  return oss.str();
}

//
// Pure formatter: builds a multi-line report string from the scan results.
// No console output; the caller decides how to render the lines.
//
std::string format_report(const std::string &path, std::uint64_t vram,
                          const HardwareProfile &hw, const Recommendation &rec,
                          int current_threads) {
  const size_t MiB = 1024 * 1024;
  std::ostringstream oss;
  oss << "=== Hali model tune ===\n";
  oss << "  Model:      " << path << "\n";
  oss << "  Total:      "
      << ((rec.expert_bytes + rec.non_expert_bytes) / MiB) << " MiB\n";
  oss << "  Non-expert: " << (rec.non_expert_bytes / MiB) << " MiB\n";
  oss << "  Experts:    " << (rec.expert_bytes / MiB) << " MiB\n";
  oss << "  Layers:     " << rec.layer_count << "\n";
  oss << "  VRAM:       " << (vram / MiB) << " MiB\n";
  oss << "  KV est:     " << (rec.kv_bytes / MiB) << " MiB\n";
  oss << "  Upload BW:  " << hw.upload_bw_gib << " GiB/s"
      << (hw.measured ? " (measured)" : " (default)") << "\n";
  oss << "  CPU BW:     " << hw.cpu_bw_gib << " GiB/s"
      << (hw.measured ? " (measured)" : " (default)") << "\n";
  if (rec.all_experts_fit) {
    oss << "  Note:       every expert fits on device, cache disabled\n";
  }
  oss << "=== Tuned settings ===\n";
  oss << "  gpu_layers:  " << rec.n_gpu_layers << "\n";
  oss << "  n_ctx:       " << rec.n_ctx << "\n";
  oss << "  n_cpu_moe:   " << rec.n_cpu_moe << "\n";
  oss << "  moe_cache:   " << rec.moe_cache_mib << " MiB (share "
      << rec.moe_cache_cpu_share << ")\n";
  oss << "  mtp:         " << (rec.mtp_enabled ? "on" : "off")
      << " (adaptive=" << (rec.mtp_adaptive ? "on" : "off") << ")\n";
  oss << "  load_mode:   " << (rec.load_mode == 1 ? "MMAP" : "AUTO") << "\n";
  oss << "  lazy_mode:   " << (rec.lazy_mode ? "on" : "off") << "\n";
  oss << "  threads:     " << threads_line(rec.n_threads, current_threads)
      << "\n";
  oss << "======================";
  return oss.str();
}

//
// Compute a runtime MoE tune report for the given model path.
// Returns a formatted report string. Empty string on failure.
//
std::string compute_runtime(const std::string &model_path,
                            KVCachePreset preset, int current_threads) {
  if (model_path.empty()) {
    return "tune: no model path specified";
  }
  std::vector<GgufTensorInfo> tensors;
  std::uint64_t vram = 0;
  HardwareProfile hw;
  if (!gather(model_path, tensors, vram, hw)) {
    return "tune: cannot use " + model_path + " (model or GPU unavailable)";
  }
  const Recommendation rec = compute(tensors, vram, hw, preset);
  return format_report(model_path, vram, hw, rec, current_threads);
}
//
// Pre-flight: attempt to load the model with current config settings.
// Returns true if the model loaded (engine is destroyed on success).
// Returns false and fills *error with a human-readable reason.
//
bool preflight(HaliConfig &cfg, std::string *error) {
  auto engine = create_engine();
  ModelLoad load;
  load.model_path = cfg.model_path_;
  load.model_shards = cfg.model_shards_;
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
    if (error != nullptr) {
      *error = std::string("model pre-flight failed: ") + engine->last_error()
             + "\nReduce gpu_layers, n_ctx, or moe_cache to fit memory.";
    }
    return false;
  }
  engine.reset();
  return true;
}
} // namespace model_tune
