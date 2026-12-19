// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// Expectations below are derived by hand from the documented constants:
//   KV = layer_count * n_ctx * 2 * 1024 * bytes_per_elem(preset)
//   Compact preset -> 0.56 bytes per element, i.e. 1146.88 bytes per layer-token
//   reserve = 512 MiB, cache target = 30% of expert bytes, 64 MiB blocks
#include <iostream>
#include <cassert>
#include <string>
#include <vector>
#include "model_tune.h"
#include "moe_layout.h"
#include "engine/engine.h"
using namespace std;
static const size_t MiB = 1024 * 1024;
//
// Builds a MoE tensor list. Sizes are exact byte totals: the per-tensor figure
// is floored and the rounding remainder is handed to the last layer, so
// expert_bytes and non_expert_bytes come out exactly as the caller asked.
//
// Expert names match the shared regex, which is the point of the test: the old
// substring check counted names the engine never places in host memory.
//
static vector<GgufTensorInfo> moe_tensors(int layer_count, size_t nonexpert_mib,
                                          size_t expert_mib) {
  vector<GgufTensorInfo> t;
  const size_t nonexpert_bytes = nonexpert_mib * MiB;
  const size_t expert_bytes = expert_mib * MiB;
  const size_t nonexpert_each =
      nonexpert_bytes / static_cast<size_t>(layer_count);
  const size_t expert_each =
      expert_bytes / static_cast<size_t>(layer_count * 2);
  const size_t nonexpert_tail = nonexpert_bytes - nonexpert_each * layer_count;
  const size_t expert_tail = expert_bytes - expert_each * layer_count * 2;
  const int last = layer_count - 1;
  for (int i = 0; i < layer_count; i++) {
    const string blk = "blk." + to_string(i) + ".";
    t.push_back({blk + "attn_q.weight",
                 nonexpert_each + (i == last ? nonexpert_tail : 0)});
    t.push_back({blk + "ffn_gate_exps",
                 expert_each + (i == last ? expert_tail : 0)});
    t.push_back({blk + "ffn_down_exps", expert_each});
  }
  return t;
}
//
// Dense tensor list: no expert tensors at all, so no cache is ever sized.
//
static vector<GgufTensorInfo> dense_tensors(int layer_count, size_t total_mib) {
  vector<GgufTensorInfo> t;
  const size_t total = total_mib * MiB;
  const size_t each = total / static_cast<size_t>(layer_count);
  const size_t tail = total - each * static_cast<size_t>(layer_count);
  for (int i = 0; i < layer_count; i++) {
    t.push_back({"blk." + to_string(i) + ".attn_q.weight",
                 each + (i == layer_count - 1 ? tail : 0)});
  }
  return t;
}
//
// Dense model: no experts, so no cache and AUTO load mode.
// 200 MiB of weights in 16 GiB leaves room for the largest candidate context.
//
static void test_compute_no_experts() {
  vector<GgufTensorInfo> tensors = {
    {"output.weight", 100 * MiB},
    {"blk.0.attn_q.weight", 50 * MiB},
    {"blk.1.attn_q.weight", 50 * MiB},
  };
  uint64_t vram = 16ULL * 1024 * MiB;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.moe_cache_mib == 0);
  assert(rec.moe_cache_cpu_share == 0.0f);
  assert(rec.n_gpu_layers == 99);
  assert(rec.load_mode == -1);
  assert(rec.mtp_enabled == true);
  assert(rec.layer_count == 2);
  assert(rec.all_experts_fit == false);
  // KV for 2 layers at 131072 tokens is ~287 MiB, easily affordable.
  assert(rec.n_ctx == 131072);
  cout << "test_compute_no_experts passed" << endl;
}
//
// MoE model that does not fit: experts stay in host memory behind a cache.
// 48 layers, 2 GiB non-expert, 12 GiB experts, 8 GiB VRAM.
//   room0 = 8192 - 2048 - 512 - KV(48,16384)=860 -> 4772 MiB
//   target 30% of 12288 = 3686 MiB, floored to a 64 MiB block -> 3648 MiB
// The cache must also be charged against the context search: 3648 MiB of cache
// leaves room for 16384 tokens only, not the 32768 it would pick without it.
// Regression: the old code scaled the whole model by n_gpu_layers/99, which
// zeroed the remainder and collapsed n_ctx to 8192 on this path.
//
static void test_compute_moe_cache() {
  auto tensors = moe_tensors(48, 2048, 12288);
  uint64_t vram = 8192ULL * MiB;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.expert_bytes == 12288 * MiB);
  assert(rec.non_expert_bytes == 2048 * MiB);
  assert(rec.layer_count == 48);
  assert(rec.all_experts_fit == false);
  assert(rec.moe_cache_mib == 3648);
  assert(rec.n_ctx == 16384);
  // ratio 25/10 = 2.5 -> top of the conservative ladder
  assert(rec.moe_cache_cpu_share == 0.8f);
  assert(rec.n_gpu_layers == 99);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == true);
  // The engine only logs n_cpu_moe; the cache is driven by moe_cache_size.
  assert(rec.n_cpu_moe == 0);
  cout << "test_compute_moe_cache passed" << endl;
}
//
// Every expert fits on the device, so no cache is needed at all.
// moe-cache-tune.py makes the same call and says to drop -cmoe.
//
static void test_compute_all_experts_fit() {
  auto tensors = moe_tensors(48, 2048, 4096);
  uint64_t vram = 16384ULL * MiB;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.all_experts_fit == true);
  assert(rec.moe_cache_mib == 0);
  assert(rec.moe_cache_cpu_share == 0.0f);
  assert(rec.n_gpu_layers == 99);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == false);
  assert(rec.n_ctx == 65536);
  cout << "test_compute_all_experts_fit passed" << endl;
}
//
// Cache capped by VRAM rather than by the 30% target.
// 4 GiB VRAM, 2 GiB non-expert, 12 GiB experts. The derived reserve for 4 GiB
// is the 256 MiB floor, not the old fixed 512 MiB.
//   room1 with KV(48,8192)=430 -> 1362 MiB, floored to a block -> 1344 MiB
//
static void test_compute_moe_vram_capped() {
  auto tensors = moe_tensors(48, 2048, 12288);
  uint64_t vram = 4096ULL * MiB;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.moe_cache_mib == 1344);
  assert(rec.n_ctx == 8192);
  assert(rec.n_gpu_layers == 99);
  cout << "test_compute_moe_vram_capped passed" << endl;
}
//
// Non-expert weights alone exceed VRAM: no cache, overflow sentinel, minimum
// context. preflight() is what reports the failure to the user.
//
static void test_compute_overflow() {
  auto tensors = moe_tensors(48, 12288, 4096);
  uint64_t vram = 8192ULL * MiB;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.moe_cache_mib == 0);
  assert(rec.n_ctx == 8192);
  assert(rec.n_gpu_layers == 999);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == true);
  assert(rec.moe_cache_cpu_share == 0.8f);
  cout << "test_compute_overflow passed" << endl;
}
//
// Empty tensor list must not divide by zero or produce a cache.
//
static void test_compute_empty_tensors() {
  vector<GgufTensorInfo> tensors;
  uint64_t vram = 8ULL * 1024 * MiB;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.moe_cache_mib == 0);
  assert(rec.n_gpu_layers == 99);
  assert(rec.load_mode == -1);
  assert(rec.layer_count == 1);
  cout << "test_compute_empty_tensors passed" << endl;
}
//
// CPU share comes from the bandwidth ratio, on a conservative ladder. The old
// code returned 0.9 for every ratio above 2.0.
//
static void test_cpu_share_ladder() {
  auto tensors = moe_tensors(48, 2048, 12288);
  uint64_t vram = 8192ULL * MiB;
  struct Case { float up; float cpu; float expect; };
  const Case cases[] = {
    {10.0f, 25.0f, 0.8f},  // ratio 2.5
    {10.0f, 18.0f, 0.5f},  // ratio 1.8
    {10.0f, 12.0f, 0.5f},  // ratio 1.2
    {10.0f, 10.0f, 0.0f},  // ratio 1.0, CPU is not faster
    {10.0f,  8.0f, 0.0f},  // ratio 0.8
  };
  for (const auto &c : cases) {
    model_tune::HardwareProfile hw;
    hw.upload_bw_gib = c.up;
    hw.cpu_bw_gib = c.cpu;
    auto rec = model_tune::compute(tensors, vram, hw);
    assert(rec.moe_cache_cpu_share == c.expect);
  }
  cout << "test_cpu_share_ladder passed" << endl;
}
//
// KV estimate must scale with context and preset, not sit at a flat 2 GiB.
//
// The comparison needs n_ctx pinned, and the window is narrow. F16 costs 3.57x
// Compact per token, so any context F16 can afford Compact can afford too; the
// only way both land on 8192 is for Compact to fit 8192 but not 16384 while F16
// fails every candidate and falls back to the floor. With 2 GiB of dense weights
// and the 256 MiB reserve that floor is 3072 MiB of VRAM:
//   Compact 8192 needs 2048 + 256 + 430 = 2734, Compact 16384 needs 3164.
//   F16 8192 needs 3840, so nothing fits and pick_ctx returns 8192.
//
static void test_kv_estimate_scales() {
  auto tensors = dense_tensors(48, 2048);
  uint64_t vram = 3072ULL * MiB;
  model_tune::HardwareProfile hw;
  auto compact = model_tune::compute(tensors, vram, hw, KVCachePreset::Compact);
  auto f16 = model_tune::compute(tensors, vram, hw, KVCachePreset::F16);
  assert(compact.n_ctx == 8192);
  assert(f16.n_ctx == 8192);
  assert(compact.kv_bytes > 0);
  assert(f16.kv_bytes > 0);
  // A flat 2 GiB estimate would have been 2048 MiB regardless of layers.
  assert(compact.kv_bytes != 2048 * MiB);
  // F16 is 2.0 bytes per element against Compact's 0.56, so the estimate is
  // 2.0/0.56 = 3.571x larger. Compact's per-element cost is not an integer, so
  // the ratio is checked to within a percent rather than exactly.
  const double ratio = static_cast<double>(f16.kv_bytes)
                     / static_cast<double>(compact.kv_bytes);
  assert(ratio > 3.56 && ratio < 3.58);
  cout << "test_kv_estimate_scales passed" << endl;
}
//
// The compute reserve must actually reduce the room for the cache.
//
// 4 GiB VRAM keeps the cache room-capped rather than target-capped, so the
// reserve has a visible effect. At 8 GiB the cache sits at the 30% target in
// both cases and the reserve changes nothing.
//
static void test_compute_reserve_applied() {
  auto tensors = moe_tensors(48, 2048, 12288);
  uint64_t vram = 4096ULL * MiB;
  model_tune::HardwareProfile none;
  none.compute_reserve_mib = 0;
  model_tune::HardwareProfile large;
  large.compute_reserve_mib = 2048;
  auto a = model_tune::compute(tensors, vram, none);
  auto b = model_tune::compute(tensors, vram, large);
  assert(a.moe_cache_mib > b.moe_cache_mib);
  cout << "test_compute_reserve_applied passed" << endl;
}
//
// Expert detection must agree with the regex the engine uses for its buffer
// override, otherwise the tuner sizes a cache from tensors that never enter it.
//
static void test_moe_layout_regex() {
  assert(moe_layout::is_expert("blk.0.ffn_gate_exps"));
  assert(moe_layout::is_expert("blk.0.ffn_down_exps"));
  assert(moe_layout::is_expert("blk.0.ffn_up_exps"));
  assert(moe_layout::is_expert("blk.0.ffn_gate_up_exps"));
  assert(moe_layout::is_expert("blk.0.ffn_gate_chexps"));
  assert(!moe_layout::is_expert("blk.0.attn_q.weight"));
  assert(!moe_layout::is_expert("blk.0.ffn_norm.weight"));
  // The old substring check matched this; the engine never caches it.
  assert(!moe_layout::is_expert("blk.0.ffn_exps.3"));
  cout << "test_moe_layout_regex passed" << endl;
}
//
// A tensor list built with expert names must be counted as experts.
//
static void test_expert_counting() {
  auto tensors = moe_tensors(4, 512, 1024);
  auto rec = model_tune::compute(tensors, 16ULL * 1024 * MiB);
  assert(rec.expert_bytes == 1024 * MiB);
  assert(rec.non_expert_bytes == 512 * MiB);
  cout << "test_expert_counting passed" << endl;
}
//
// format_report() must produce clean output: no ANSI escapes, no trailing newline.
//
static void test_format_report_clean() {
  auto tensors = moe_tensors(4, 512, 1024);
  auto rec = model_tune::compute(tensors, 16ULL * 1024 * MiB);
  model_tune::HardwareProfile hw;
  auto report = model_tune::format_report("/test/model.gguf", 16ULL * 1024 * MiB, hw, rec);
  // No ANSI escape sequences.
  assert(report.find("\033") == std::string::npos);
  // No trailing newline.
  assert(!report.empty() && report.back() != '\n');
  // Contains expected sections.
  assert(report.find("=== Hali model tune ===") != std::string::npos);
  assert(report.find("=== Tuned settings ===") != std::string::npos);
  assert(report.find("======================") != std::string::npos);
  cout << "test_format_report_clean passed" << endl;
}
//
// preflight() with an unreachable model must fill *error and return false.
//
static void test_preflight_error() {
  HaliConfig cfg;
  cfg.model_path_ = "/nonexistent/model.gguf";
  std::string error;
  bool ok = model_tune::preflight(cfg, &error);
  assert(!ok);
  assert(!error.empty());
  cout << "test_preflight_error passed" << endl;
}
//
// The staged pipeline must report every stage exactly once, in order.
//
static void test_stage_count() {
  assert(model_tune::stage_count() == 5);
  cout << "test_stage_count passed" << endl;
}
//
// Thread guard rail: a value chosen by hand must survive every tune run, and an
// unset value must take the recommendation.
//
static void test_apply_guard_rail() {
  HaliConfig cfg;
  cfg.n_threads_ = 0;
  cfg.n_threads_batch_ = 0;
  model_tune::Recommendation rec;
  rec.n_threads = 8;
  rec.n_threads_batch = 8;
  auto applied = model_tune::apply(cfg, rec);
  assert(applied.threads_applied);
  assert(applied.threads_batch_applied);
  assert(cfg.n_threads_ == 8);
  assert(cfg.n_threads_batch_ == 8);
  // A hand-set value is reported back as kept, not silently overwritten.
  cfg.n_threads_ = 5;
  cfg.n_threads_batch_ = 0;
  auto kept = model_tune::apply(cfg, rec);
  assert(!kept.threads_applied);
  assert(kept.threads_kept == 5);
  assert(cfg.n_threads_ == 5);
  assert(kept.threads_batch_applied);
  assert(cfg.n_threads_batch_ == 8);
  // Zero on the recommendation means "no advice", so neither field is touched.
  HaliConfig fresh;
  fresh.n_threads_ = 0;
  fresh.n_threads_batch_ = 0;
  model_tune::Recommendation silent;
  auto none = model_tune::apply(fresh, silent);
  assert(!none.threads_applied);
  assert(!none.threads_batch_applied);
  assert(fresh.n_threads_ == 0);
  assert(fresh.n_threads_batch_ == 0);
  cout << "test_apply_guard_rail passed" << endl;
}
//
// A failed tune must leave the report untouched and explain itself in *error,
// so the UI never shows a summary for settings that were never applied.
//
static void test_tune_staged_failure_report() {
  HaliConfig cfg;
  cfg.model_path_ = "/nonexistent/model.gguf";
  std::string error;
  std::string report = "untouched";
  const bool ok = model_tune::tune_staged(cfg, nullptr, nullptr, &error, &report);
  assert(!ok);
  assert(!error.empty());
  assert(report == "untouched");
  cout << "test_tune_staged_failure_report passed" << endl;
}
//
// The derived reserve must agree with an explicit override of the same value,
// and an override large enough to swallow the card must zero the cache.
//
// 4 GiB of VRAM derives the 256 MiB floor, so the two profiles have to produce
// identical numbers. An 8 GiB reserve on a 4 GiB card leaves nothing for the
// cache, which is the cliff the derivation exists to avoid.
//
static void test_reserve_scales() {
  auto tensors = moe_tensors(48, 2048, 12288);
  uint64_t vram = 4096ULL * MiB;
  model_tune::HardwareProfile derived;
  model_tune::HardwareProfile explicit256;
  explicit256.compute_reserve_mib = 256;
  model_tune::HardwareProfile huge;
  huge.compute_reserve_mib = 8192;
  auto a = model_tune::compute(tensors, vram, derived);
  auto b = model_tune::compute(tensors, vram, explicit256);
  assert(a.moe_cache_mib == b.moe_cache_mib);
  assert(a.n_ctx == b.n_ctx);
  assert(a.kv_bytes == b.kv_bytes);
  assert(a.moe_cache_mib == 1344);
  auto c = model_tune::compute(tensors, vram, huge);
  assert(c.moe_cache_mib == 0);
  cout << "test_reserve_scales passed" << endl;
}
//
// Batch ladder: the room left after weights, cache and KV decides the logical
// and physical batch. hali's config default of 512 is four times smaller on the
// logical batch than upstream, which costs scheduler round-trips on long
// prompts because llama_sb.cpp chunks by llama_n_batch().
//
static void test_batch_ladder() {
  // 512 MiB of dense weights on 16 GiB: 93% of the card is free.
  auto roomy = model_tune::compute(dense_tensors(4, 512), 16384ULL * MiB);
  assert(roomy.n_batch == 2048);
  assert(roomy.n_ubatch == 1024);
  // 3 GiB of dense weights on 4 GiB: 14% free, the middle rung.
  auto tight = model_tune::compute(dense_tensors(48, 3072), 4096ULL * MiB);
  assert(tight.n_batch == 1024);
  assert(tight.n_ubatch == 512);
  cout << "test_batch_ladder passed" << endl;
}
//
// apply() carries the batch recommendation into the config, and a zero
// recommendation leaves the config alone.
//
static void test_apply_batch() {
  HaliConfig cfg;
  model_tune::Recommendation rec;
  rec.n_batch = 2048;
  rec.n_ubatch = 1024;
  model_tune::apply(cfg, rec);
  assert(cfg.n_batch_ == 2048);
  assert(cfg.n_ubatch_ == 1024);
  // Zero means "no advice", so neither field is touched.
  HaliConfig fresh;
  model_tune::Recommendation silent;
  model_tune::apply(fresh, silent);
  assert(fresh.n_batch_ == 512);
  assert(fresh.n_ubatch_ == 0);
  cout << "test_apply_batch passed" << endl;
}
void model_tune_test() {
  test_compute_no_experts();
  test_compute_moe_cache();
  test_compute_all_experts_fit();
  test_compute_moe_vram_capped();
  test_compute_overflow();
  test_compute_empty_tensors();
  test_cpu_share_ladder();
  test_kv_estimate_scales();
  test_compute_reserve_applied();
  test_reserve_scales();
  test_batch_ladder();
  test_apply_batch();
  test_moe_layout_regex();
  test_expert_counting();
  test_format_report_clean();
  test_preflight_error();
  test_stage_count();
  test_apply_guard_rail();
  test_tune_staged_failure_report();
}