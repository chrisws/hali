// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include <iostream>
#include <cassert>
#include <vector>
#include "model_tune.h"
#include "engine/engine.h"
using namespace std;
static void test_compute_no_experts() {
  vector<GgufTensorInfo> tensors = {
    {"output.weight", 100 * 1024 * 1024},
    {"blk.0.attn_q.weight", 50 * 1024 * 1024},
    {"blk.1.attn_q.weight", 50 * 1024 * 1024},
  };
  uint64_t vram = 16ULL * 1024 * 1024 * 1024;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.moe_cache_mib == 0);
  assert(rec.moe_cache_cpu_share == 0.0f);
  assert(rec.n_gpu_layers == 99);
  assert(rec.n_ctx == 65536);
  assert(rec.mtp_enabled == true);
  assert(rec.load_mode == -1);
  cout << "test_compute_no_experts passed" << endl;
}
static void test_compute_moe_fits() {
  vector<GgufTensorInfo> tensors;
  tensors.push_back({"output.weight", 1024ULL * 1024 * 1024});
  tensors.push_back({"blk.0.attn_q.weight", 1024ULL * 1024 * 1024});
  for (int i = 0; i < 8; i++) {
    tensors.push_back({"blk.0.ffn_exps." + to_string(i), 512ULL * 1024 * 1024});
  }
  uint64_t vram = 24ULL * 1024 * 1024 * 1024;
  auto rec = model_tune::compute(tensors, vram);
  // 30% of 4 GiB = 1216 MiB, VRAM cap = 24-2-2 = 20 GiB >> 1216
  assert(rec.moe_cache_mib == 1216);
  // Default hw: cpu_bw=25, upload_bw=10, ratio=2.5 > 2.0 -> 0.9
  assert(rec.moe_cache_cpu_share == 0.9f);
  assert(rec.n_gpu_layers == 99);
  assert(rec.mtp_enabled == true);
  assert(rec.mtp_adaptive == true);
  assert(rec.load_mode == -1);
  cout << "test_compute_moe_fits passed" << endl;
}
static void test_compute_moe_exceeds_vram() {
  vector<GgufTensorInfo> tensors;
  tensors.push_back({"output.weight", 4ULL * 1024 * 1024 * 1024});
  tensors.push_back({"blk.0.attn_q.weight", 4ULL * 1024 * 1024 * 1024});
  for (int i = 0; i < 32; i++) {
    tensors.push_back({"blk.0.ffn_exps." + to_string(i), 512ULL * 1024 * 1024});
  }
  uint64_t vram = 12ULL * 1024 * 1024 * 1024;
  auto rec = model_tune::compute(tensors, vram);
  // 30% of 16 GiB = 4864 MiB, but VRAM cap = 12-8-2 = 2 GiB = 2048 MiB
  assert(rec.moe_cache_mib == 2048);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == true);
  assert(rec.n_gpu_layers == 999);
  assert(rec.mtp_enabled == true);
  cout << "test_compute_moe_exceeds_vram passed" << endl;
}
static void test_compute_moe_nonexpert_fits_but_total_doesnt() {
  vector<GgufTensorInfo> tensors;
  tensors.push_back({"output.weight", 1400ULL * 1024 * 1024});
  tensors.push_back({"blk.0.attn_q.weight", 1400ULL * 1024 * 1024});
  for (int i = 0; i < 38; i++) {
    tensors.push_back({"blk.0.ffn_exps." + to_string(i), 518ULL * 1024 * 1024});
  }
  uint64_t vram = 15900ULL * 1024 * 1024;
  auto rec = model_tune::compute(tensors, vram);
  // 30% of 19684 MiB = 5888 MiB, VRAM cap = 15900-2800-2048 = 11052 > 5888
  assert(rec.n_gpu_layers == 99);
  assert(rec.n_cpu_moe == 1);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == true);
  assert(rec.mtp_enabled == true);
  assert(rec.mtp_adaptive == true);
  assert(rec.moe_cache_mib > 0);
  cout << "test_compute_moe_nonexpert_fits_but_total_doesnt passed" << endl;
}
static void test_compute_empty_tensors() {
  vector<GgufTensorInfo> tensors;
  uint64_t vram = 8ULL * 1024 * 1024 * 1024;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.moe_cache_mib == 0);
  assert(rec.n_gpu_layers == 99);
  assert(rec.load_mode == -1);
  cout << "test_compute_empty_tensors passed" << endl;
}
static void test_compute_moe_64_layers_qwen4_scenario() {
  vector<GgufTensorInfo> tensors;
  const size_t MiB = 1024 * 1024;
  tensors.push_back({"output.weight", 2813ULL * MiB / 64});
  for (int i = 0; i < 64; i++) {
    tensors.push_back({"blk." + to_string(i) + ".attn_q.weight",
                       2813ULL * MiB / 64});
  }
  for (int i = 0; i < 64; i++) {
    for (int e = 0; e < 2; e++) {
      tensors.push_back({"blk." + to_string(i) + ".ffn_exps." + to_string(e),
                         19744ULL * MiB / 128});
    }
  }
  uint64_t vram = 15906ULL * MiB;
  auto rec = model_tune::compute(tensors, vram);
  // 30% of ~19744 MiB = 5888 MiB, VRAM cap = 15906-2813-2048 = 11045 > 5888
  assert(rec.moe_cache_mib == 5888);
  assert(rec.n_gpu_layers == 99);
  assert(rec.n_cpu_moe == 64);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == true);
  assert(rec.mtp_enabled == true);
  assert(rec.mtp_adaptive == true);
  cout << "test_compute_moe_64_layers_qwen4_scenario passed" << endl;
}
static void test_compute_moe_true_overflow() {
  vector<GgufTensorInfo> tensors;
  const size_t MiB = 1024 * 1024;
  tensors.push_back({"output.weight", 6ULL * 1024 * MiB});
  tensors.push_back({"blk.0.attn_q.weight", 6ULL * 1024 * MiB});
  for (int i = 0; i < 16; i++) {
    tensors.push_back({"blk.0.ffn_exps." + to_string(i), 512ULL * MiB});
  }
  uint64_t vram = 8ULL * 1024 * MiB;
  auto rec = model_tune::compute(tensors, vram);
  // Non-expert (12 GiB) alone exceeds VRAM (8 GiB) -> no room for cache
  assert(rec.moe_cache_mib == 0);
  assert(rec.moe_cache_cpu_share == 0.0f);
  assert(rec.n_gpu_layers == 999);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == true);
  cout << "test_compute_moe_true_overflow passed" << endl;
}
//
// Qwen4-35B-A3B real hardware scenario from moe-cache-tune.py results.
// 19216 MiB experts, 15506 MiB free VRAM, cache capped at 2432 MiB.
//
static void test_compute_qwen4_real_hardware() {
  vector<GgufTensorInfo> tensors;
  const size_t MiB = 1024 * 1024;
  // Non-expert: ~2813 MiB across 64 layers
  tensors.push_back({"output.weight", 2813ULL * MiB / 64});
  for (int i = 0; i < 64; i++) {
    tensors.push_back({"blk." + to_string(i) + ".attn_q.weight",
                       2813ULL * MiB / 64});
  }
  // Experts: ~19216 MiB (128 experts per layer, 64 layers)
  for (int i = 0; i < 64; i++) {
    for (int e = 0; e < 128; e++) {
      tensors.push_back({"blk." + to_string(i) + ".ffn_exps." + to_string(e),
                         19216ULL * MiB / (64 * 128)});
    }
  }
  // 15506 MiB free VRAM (from tune output)
  uint64_t vram = 15506ULL * MiB;
  // Real hardware: upload 8.6 GiB/s, CPU 27.1 GiB/s
  model_tune::HardwareProfile hw;
  hw.upload_bw_gib = 8.6f;
  hw.cpu_bw_gib = 27.1f;
  auto rec = model_tune::compute(tensors, vram, hw);
  // 30% of 19216 MiB = 5764 MiB, but VRAM cap = 15506-2813-2048 = 10645 MiB
  // min(5764, 10645) = 5764 -> rounded to 64 MiB = 5760 MiB
  // Wait: 5764/64 = 90.06 -> 90*64 = 5760
  assert(rec.moe_cache_mib == 5760);
  // ratio = 27.1/8.6 = 3.15 > 2.0 -> share 0.9
  assert(rec.moe_cache_cpu_share == 0.9f);
  // Total > VRAM -> experts to CPU
  assert(rec.n_cpu_moe == 64);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == true);
  cout << "test_compute_qwen4_real_hardware passed" << endl;
}
//
// Test VRAM cap: cache target exceeds available VRAM.
//
static void test_compute_moe_vram_capped() {
  vector<GgufTensorInfo> tensors;
  const size_t MiB = 1024 * 1024;
  // Non-expert: 4 GiB
  tensors.push_back({"output.weight", 2ULL * 1024 * MiB});
  tensors.push_back({"blk.0.attn_q.weight", 2ULL * 1024 * MiB});
  // Experts: 16 GiB
  for (int i = 0; i < 32; i++) {
    tensors.push_back({"blk.0.ffn_exps." + to_string(i), 512ULL * MiB});
  }
  // VRAM: 10 GiB -> cap = 10-4-2 = 4 GiB = 4096 MiB
  uint64_t vram = 10ULL * 1024 * MiB;
  auto rec = model_tune::compute(tensors, vram);
  // 30% of 16 GiB = 4864 MiB, VRAM cap = 4096 MiB
  // min(4864, 4096) = 4096 MiB
  assert(rec.moe_cache_mib == 4096);
  cout << "test_compute_moe_vram_capped passed" << endl;
}
//
// Test CPU share estimation with different BW ratios.
//
static void test_cpu_share_bw_ratio() {
  vector<GgufTensorInfo> tensors;
  const size_t MiB = 1024 * 1024;
  tensors.push_back({"output.weight", 1024ULL * MiB});
  tensors.push_back({"blk.0.attn_q.weight", 1024ULL * MiB});
  for (int i = 0; i < 8; i++) {
    tensors.push_back({"blk.0.ffn_exps." + to_string(i), 512ULL * MiB});
  }
  uint64_t vram = 24ULL * 1024 * MiB;
  // ratio > 2.0 -> 0.9
  {
    model_tune::HardwareProfile hw{10.0f, 25.0f}; // ratio 2.5
    auto rec = model_tune::compute(tensors, vram, hw);
    assert(rec.moe_cache_cpu_share == 0.9f);
  }
  // ratio > 1.5 -> 0.8
  {
    model_tune::HardwareProfile hw{10.0f, 18.0f}; // ratio 1.8
    auto rec = model_tune::compute(tensors, vram, hw);
    assert(rec.moe_cache_cpu_share == 0.8f);
  }
  // ratio > 1.0 -> 0.6
  {
    model_tune::HardwareProfile hw{10.0f, 12.0f}; // ratio 1.2
    auto rec = model_tune::compute(tensors, vram, hw);
    assert(rec.moe_cache_cpu_share == 0.6f);
  }
  // ratio <= 1.0 -> 0.3
  {
    model_tune::HardwareProfile hw{10.0f, 8.0f}; // ratio 0.8
    auto rec = model_tune::compute(tensors, vram, hw);
    assert(rec.moe_cache_cpu_share == 0.3f);
  }
  cout << "test_cpu_share_bw_ratio passed" << endl;
}
//
// Test zero VRAM cap (non-expert alone exceeds VRAM).
//
static void test_compute_moe_zero_vram_cap() {
  vector<GgufTensorInfo> tensors;
  const size_t MiB = 1024 * 1024;
  // Non-expert: 10 GiB
  tensors.push_back({"output.weight", 5ULL * 1024 * MiB});
  tensors.push_back({"blk.0.attn_q.weight", 5ULL * 1024 * MiB});
  // Experts: 4 GiB
  for (int i = 0; i < 8; i++) {
    tensors.push_back({"blk.0.ffn_exps." + to_string(i), 512ULL * MiB});
  }
  // VRAM: 8 GiB < non-expert(10) + KV(2) = 12 GiB -> cap = 0
  uint64_t vram = 8ULL * 1024 * MiB;
  auto rec = model_tune::compute(tensors, vram);
  assert(rec.moe_cache_mib == 0);
  assert(rec.moe_cache_cpu_share == 0.0f);
  assert(rec.n_gpu_layers == 999);
  assert(rec.load_mode == 1);
  assert(rec.lazy_mode == true);
  cout << "test_compute_moe_zero_vram_cap passed" << endl;
}
void model_tune_test() {
  test_compute_no_experts();
  test_compute_moe_fits();
  test_compute_moe_exceeds_vram();
  test_compute_moe_nonexpert_fits_but_total_doesnt();
  test_compute_empty_tensors();
  test_compute_moe_64_layers_qwen4_scenario();
  test_compute_moe_true_overflow();
  test_compute_qwen4_real_hardware();
  test_compute_moe_vram_capped();
  test_cpu_share_bw_ratio();
  test_compute_moe_zero_vram_cap();
}