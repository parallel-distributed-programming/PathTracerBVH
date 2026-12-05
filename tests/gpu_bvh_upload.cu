// gpu_bvh_upload.cu : device upload round-trip and ownership checks
// nvcc -std=c++17 -Isrc/include tests/gpu_bvh_upload.cu src/gpu_bvh.cu src/bvh.cc src/geometry.cc -o /tmp/gpu_bvh_upload
#include "gpu_bvh.cuh"
#include <cuda_runtime.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <type_traits>

static_assert(!std::is_copy_constructible<GpuBVH>::value, "GpuBVH owns its buffers");
static_assert(!std::is_copy_assignable<GpuBVH>::value, "GpuBVH owns its buffers");

template <typename T>
static void check_copy(const T* device, const std::vector<T>& expected) {
  std::vector<T> actual(expected.size());
  assert(cudaMemcpy(actual.data(), device, actual.size() * sizeof(T),
                    cudaMemcpyDeviceToHost) == cudaSuccess);
  assert(std::memcmp(actual.data(), expected.data(), actual.size() * sizeof(T)) == 0);
}

int main() {
  int devices = 0;
  cudaError_t error = cudaGetDeviceCount(&devices);
  if (error != cudaSuccess || devices == 0) {
    fprintf(stderr, "SKIP: CUDA device unavailable (%s)\n", cudaGetErrorString(error));
    return 77;
  }
  std::vector<Triangle> triangles = {
    {Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), 2},
    {Vec3(0, 0, 2), Vec3(1, 0, 2), Vec3(0, 1, 2), 3}
  };
  BVH bvh;
  bvh.build(triangles, 1);
  BVH empty;
  GpuBVH gpu;
  assert(gpu.view().nodes == nullptr && gpu.view().num_nodes == 0);
  assert(gpu.upload(empty, {}));
  for (int i = 0; i < 2; i++) {
    assert(gpu.upload(bvh, triangles));
    BVHDeviceView view = gpu.view();
    assert(view.num_nodes == static_cast<int>(bvh.nodes.size()));
    assert(view.num_tris == static_cast<int>(triangles.size()));
    check_copy(view.nodes, bvh.nodes);
    check_copy(view.tri_index, bvh.tri_index);
    check_copy(view.triangles, triangles);
    assert(!gpu.upload(bvh, {}));
    assert(gpu.view().nodes == view.nodes);
  }
  assert(gpu.upload(empty, {}));
  BVHDeviceView view = gpu.view();
  assert(!view.nodes && !view.tri_index && !view.triangles);
  assert(view.num_nodes == 0 && view.num_tris == 0);
  assert(gpu.upload(bvh, triangles));
  puts("GPU BVH upload checks passed");
}
