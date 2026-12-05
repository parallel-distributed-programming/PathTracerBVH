// bvh.h : bounding volume hierarchy over triangles
#pragma once
#include "geometry.h"
#include <vector>

struct BVHNode {
  AABB box;
  int left = -1, right = -1;  // child node indices (-1 for leaf)
  int first = 0, count = 0;   // range in BVH::tri_index (leaf only)
};

struct BVHBuildOptions {
  bool parallel = false;
  int task_cutoff = 2048;  // subtrees at or below this size run serially
};

struct BVH {
  std::vector<BVHNode> nodes;  // nodes[0] is the root
  std::vector<int> tri_index;  // permutation of triangle indices

  // Build over `tris` with a median split on the longest axis of the centroid
  // bounds. leaf_size: max triangles per leaf. Parallel construction requires
  // an OpenMP build and preserves the serial node layout and triangle order.
  // Throws invalid_argument for nonpositive leaf_size/task_cutoff or unavailable
  // OpenMP, and length_error if triangle or node indices cannot fit in int.
  void build(const std::vector<Triangle>& tris, int leaf_size,
             const BVHBuildOptions& options = {});

  // Closest hit (iterative traversal with an explicit stack);
  // returns true if anything was hit
  bool intersect(const Ray& r, const std::vector<Triangle>& tris, Hit& hit) const;

  // statistics for the performance analysis
  int depth() const;

 private:
  void build_rec(const std::vector<Triangle>& tris, const std::vector<Vec3>& centroids,
                 int id, int first, int count, int leaf_size, bool parallel, int task_cutoff);
  int depth_rec(int node) const;
};
