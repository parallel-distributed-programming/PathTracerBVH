// gpu_bvh.cuh : CUDA BVH storage and batched ray intersection interfaces
#pragma once
#include "bvh.h"
#include <type_traits>

struct BVHDeviceView {
  const BVHNode* nodes = nullptr;
  const int* tri_index = nullptr;
  const Triangle* triangles = nullptr;
  int num_nodes = 0;
  int num_tris = 0;
};

static_assert(std::is_trivially_copyable<BVHDeviceView>::value,
              "BVHDeviceView must support direct device copies");
static_assert(std::is_trivially_copyable<BVHNode>::value,
              "BVHNode must support direct device copies");
static_assert(std::is_trivially_copyable<Triangle>::value,
              "Triangle must support direct device copies");

class GpuBVH {
 public:
  GpuBVH();
  ~GpuBVH();
  GpuBVH(const GpuBVH&) = delete;
  GpuBVH& operator=(const GpuBVH&) = delete;

  // Failure preserves the previous upload; an empty BVH clears the buffers.
  bool upload(const BVH& bvh, const std::vector<Triangle>& triangles);
  // Borrowed pointers remain valid until a successful upload or destruction.
  BVHDeviceView view() const;

 private:
  BVHNode* nodes_ = nullptr;
  int* tri_index_ = nullptr;
  Triangle* triangles_ = nullptr;
  int num_nodes_ = 0;
  int num_tris_ = 0;
};

// Returns fresh closest hits (t=kInf, material=-1 on a miss); input hits is ignored.
// Failure leaves hits untouched. An empty ray batch clears hits and succeeds.
bool intersect_rays_gpu(const GpuBVH& bvh, const std::vector<Ray>& rays,
                        std::vector<Hit>& hits);

#ifdef __CUDACC__
__device__ bool bvh_intersect_gpu(const BVHDeviceView& bvh, const Ray& r, Hit& hit);
__global__ void intersect_rays_kernel(BVHDeviceView bvh, const Ray* rays,
                                      Hit* hits, int num_rays);
#endif
