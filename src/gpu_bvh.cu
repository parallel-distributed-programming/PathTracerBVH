// gpu_bvh.cu : CUDA BVH storage and ray intersection
#include "gpu_bvh.cuh"
#include <cuda_runtime.h>
#include <climits>
#include <cstdio>
#include <utility>

static bool check_cuda(cudaError_t error, const char* operation) {
  if (error == cudaSuccess) return true;
  fprintf(stderr, "%s failed: %s\n", operation, cudaGetErrorString(error));
  return false;
}

GpuBVH::GpuBVH() = default;

GpuBVH::~GpuBVH() {
  if (triangles_) check_cuda(cudaFree(triangles_), "cudaFree triangles");
  if (tri_index_) check_cuda(cudaFree(tri_index_), "cudaFree tri_index");
  if (nodes_) check_cuda(cudaFree(nodes_), "cudaFree nodes");
}

bool GpuBVH::upload(const BVH& bvh, const std::vector<Triangle>& triangles) {
  if (bvh.nodes.size() > INT_MAX || triangles.size() > INT_MAX ||
      bvh.tri_index.size() != triangles.size() ||
      bvh.nodes.empty() != triangles.empty()) {
    fprintf(stderr, "GPU BVH upload: inconsistent arrays or counts exceed int range\n");
    return false;
  }

  // Keep the previous upload usable if any allocation or copy fails.
  GpuBVH next;
  next.num_nodes_ = static_cast<int>(bvh.nodes.size());
  next.num_tris_ = static_cast<int>(triangles.size());
  if (next.num_nodes_ > 0) {
    size_t nodes_bytes = bvh.nodes.size() * sizeof(BVHNode);
    size_t index_bytes = bvh.tri_index.size() * sizeof(int);
    size_t triangles_bytes = triangles.size() * sizeof(Triangle);
    if (!check_cuda(cudaMalloc(reinterpret_cast<void**>(&next.nodes_), nodes_bytes),
                    "cudaMalloc nodes") ||
        !check_cuda(cudaMalloc(reinterpret_cast<void**>(&next.tri_index_), index_bytes),
                    "cudaMalloc tri_index") ||
        !check_cuda(cudaMalloc(reinterpret_cast<void**>(&next.triangles_), triangles_bytes),
                    "cudaMalloc triangles")) return false;
    if (!check_cuda(cudaMemcpy(next.nodes_, bvh.nodes.data(), nodes_bytes,
                               cudaMemcpyHostToDevice), "cudaMemcpy nodes") ||
        !check_cuda(cudaMemcpy(next.tri_index_, bvh.tri_index.data(), index_bytes,
                               cudaMemcpyHostToDevice), "cudaMemcpy tri_index") ||
        !check_cuda(cudaMemcpy(next.triangles_, triangles.data(), triangles_bytes,
                               cudaMemcpyHostToDevice), "cudaMemcpy triangles")) return false;
  }

  std::swap(nodes_, next.nodes_);
  std::swap(tri_index_, next.tri_index_);
  std::swap(triangles_, next.triangles_);
  std::swap(num_nodes_, next.num_nodes_);
  std::swap(num_tris_, next.num_tris_);
  return true;
}

BVHDeviceView GpuBVH::view() const {
  return {nodes_, tri_index_, triangles_, num_nodes_, num_tris_};
}

__device__ bool bvh_intersect_gpu(const BVHDeviceView& bvh, const Ray& r, Hit& hit) {
  if (bvh.num_nodes == 0) return false;
  Vec3 inv_d(1.0 / r.d.x, 1.0 / r.d.y, 1.0 / r.d.z);
  bool found = false;
  int stack[64];
  int sp = 0;
  stack[sp++] = 0;
  while (sp > 0) {
    const BVHNode& node = bvh.nodes[stack[--sp]];
    if (!node.box.intersect(r, inv_d, kEps, hit.t)) continue;
    if (node.left < 0) {
      for (int i = node.first; i < node.first + node.count; i++) {
        if (::intersect(r, bvh.triangles[bvh.tri_index[i]], hit)) {
          hit.tri_id = bvh.tri_index[i];
          found = true;
        }
      }
    } else {
      // BVH::build uses balanced median splits; 64 entries suffice for int counts.
      stack[sp++] = node.right;
      stack[sp++] = node.left;
    }
  }
  return found;
}

__global__ void intersect_rays_kernel(BVHDeviceView bvh, const Ray* rays,
                                      Hit* hits, int num_rays) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= num_rays) return;
  Hit hit;
  bvh_intersect_gpu(bvh, rays[i], hit);
  hits[i] = hit;
}

struct GpuRayBatch {
  Ray* rays = nullptr;
  Hit* hits = nullptr;

  ~GpuRayBatch() {
    if (hits) check_cuda(cudaFree(hits), "cudaFree hits");
    if (rays) check_cuda(cudaFree(rays), "cudaFree rays");
  }
};

bool intersect_rays_gpu(const GpuBVH& bvh, const std::vector<Ray>& rays,
                        std::vector<Hit>& hits) {
  if (rays.size() > INT_MAX) {
    fprintf(stderr, "GPU ray intersection: ray count exceeds int range\n");
    return false;
  }
  if (rays.empty()) {
    hits.clear();
    return true;
  }

  GpuRayBatch batch;
  size_t ray_bytes = rays.size() * sizeof(Ray);
  size_t hit_bytes = rays.size() * sizeof(Hit);
  if (!check_cuda(cudaMalloc(reinterpret_cast<void**>(&batch.rays), ray_bytes),
                  "cudaMalloc rays") ||
      !check_cuda(cudaMalloc(reinterpret_cast<void**>(&batch.hits), hit_bytes),
                  "cudaMalloc hits") ||
      !check_cuda(cudaMemcpy(batch.rays, rays.data(), ray_bytes, cudaMemcpyHostToDevice),
                  "cudaMemcpy rays")) return false;

  int num_rays = static_cast<int>(rays.size());
  constexpr int kThreads = 256;
  int blocks = 1 + (num_rays - 1) / kThreads;
  intersect_rays_kernel<<<blocks, kThreads>>>(bvh.view(), batch.rays, batch.hits, num_rays);
  if (!check_cuda(cudaGetLastError(), "intersect_rays_kernel launch") ||
      !check_cuda(cudaDeviceSynchronize(), "intersect_rays_kernel execution")) return false;

  std::vector<Hit> result(rays.size());
  if (!check_cuda(cudaMemcpy(result.data(), batch.hits, hit_bytes, cudaMemcpyDeviceToHost),
                  "cudaMemcpy hits")) return false;
  hits.swap(result);
  return true;
}
