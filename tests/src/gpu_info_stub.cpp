// Test stub for gpu_info - avoids ggml backend dependencies.
#include "gpu_info.h"
namespace gpu_info {
namespace {
// Mirrors the real implementation so tuner tests can exercise the probe path.
float s_upload_bw = 0.0f;
float s_cpu_bw = 0.0f;
} // namespace
void set_vram_bytes(uint64_t bytes) {
  (void)bytes;
}
uint64_t vram_bytes() {
  return 0;
}
int kv_restart_threshold() {
  return 75;
}
float upload_bandwidth_gib() {
  return (s_upload_bw > 0.0f) ? s_upload_bw : 10.0f;
}
float cpu_bandwidth_gib() {
  return (s_cpu_bw > 0.0f) ? s_cpu_bw : 25.0f;
}
void set_upload_bandwidth(float gib) {
  s_upload_bw = gib;
}
void set_cpu_bandwidth(float gib) {
  s_cpu_bw = gib;
}
bool has_upload_override() {
  return s_upload_bw > 0.0f;
}
bool has_cpu_override() {
  return s_cpu_bw > 0.0f;
}
} // namespace gpu_info