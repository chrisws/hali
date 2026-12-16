// Test stub for gpu_info - avoids ggml backend dependencies.
#include "gpu_info.h"
namespace gpu_info {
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
  return 10.0f;
}
float cpu_bandwidth_gib() {
  return 25.0f;
}
void set_upload_bandwidth(float gib) {
  (void)gib;
}
void set_cpu_bandwidth(float gib) {
  (void)gib;
}
} // namespace gpu_info