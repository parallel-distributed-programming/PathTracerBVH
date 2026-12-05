#include "bvh.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace {

// Median splits give each node at depth d either floor(n / 2^d) or
// ceil(n / 2^d) triangles. Count the complete levels, then the remaining
// oversized leaves. This avoids a separate traversal or shared count cache.
size_t subtree_nodes(size_t count, size_t leaf_size) {
  if (count <= leaf_size) return 1;
  size_t width = 1;
  while (count / width > leaf_size) width *= 2;
  size_t result = 2 * width - 1;
  if (count / width == leaf_size) result += 2 * (count % width);
  return result;
}

}  // namespace

void BVH::build(const std::vector<Triangle>& tris, int leaf_size,
                const BVHBuildOptions& options) {
  if (leaf_size < 1 || options.task_cutoff < 1)
    throw std::invalid_argument("BVH leaf_size and task_cutoff must be positive");
#ifndef _OPENMP
  if (options.parallel)
    throw std::invalid_argument("parallel BVH construction requires OpenMP");
#endif
  const size_t max_index = (size_t)std::numeric_limits<int>::max();
  if (tris.size() > max_index)
    throw std::length_error("BVH triangle indices exceed int range");
  const size_t node_count = tris.empty() ? 0 : subtree_nodes(tris.size(), (size_t)leaf_size);
  if (node_count > max_index)
    throw std::length_error("BVH node indices exceed int range");

  nodes.clear();
  tri_index.resize(tris.size());
  if (tris.empty()) return;
  nodes.resize(node_count);
  std::vector<Vec3> centroids(tris.size());
#ifdef _OPENMP
  if (options.parallel && tris.size() > (size_t)options.task_cutoff) {
    // One team initializes the independent elements and executes the whole tree.
    #pragma omp parallel
    {
      #pragma omp for schedule(static)
      for (size_t i = 0; i < tris.size(); i++) {
        tri_index[i] = (int)i;
        centroids[i] = (tris[i].v0 + tris[i].v1 + tris[i].v2) / 3.0;
      }
      #pragma omp single
      build_rec(tris, centroids, 0, 0, (int)tris.size(), leaf_size, true, options.task_cutoff);
    }
    return;
  }
#endif
  for (size_t i = 0; i < tris.size(); i++) {
    tri_index[i] = (int)i;
    centroids[i] = (tris[i].v0 + tris[i].v1 + tris[i].v2) / 3.0;
  }
  build_rec(tris, centroids, 0, 0, (int)tris.size(), leaf_size, false, options.task_cutoff);
}

void BVH::build_rec(const std::vector<Triangle>& tris, const std::vector<Vec3>& centroids,
                    int id, int first, int count, int leaf_size, bool parallel, int task_cutoff) {
#ifndef _OPENMP
  (void)parallel;
#endif
  AABB box, cbox;
  for (int i = first; i < first + count; i++) {
    box.expand(bounds(tris[tri_index[i]]));
    cbox.expand(centroids[tri_index[i]]);
  }
  nodes[id].box = box;
  if (count <= leaf_size) {
    nodes[id].first = first;
    nodes[id].count = count;
    return;
  }
  // split at the median along the longest axis of the centroid bounds
  Vec3 ext = cbox.hi - cbox.lo;
  int axis = (ext.x > ext.y && ext.x > ext.z) ? 0 : (ext.y > ext.z ? 1 : 2);
  int mid = first + count / 2;
  std::nth_element(tri_index.begin() + first, tri_index.begin() + mid, tri_index.begin() + first + count,
                   [&](int a, int b) { return centroids[a][axis] < centroids[b][axis]; });
  const int left_count = mid - first;
  const int right_count = count - left_count;
  const int left = id + 1;
  const int right = left + (int)subtree_nodes((size_t)left_count, (size_t)leaf_size);
  nodes[id].left = left;
  nodes[id].right = right;
#ifdef _OPENMP
  if (parallel && count > task_cutoff) {
    // Partitioning is finished. Children own disjoint tri_index and node ranges.
    #pragma omp task shared(tris, centroids) firstprivate(left, first, left_count, leaf_size, task_cutoff)
    build_rec(tris, centroids, left, first, left_count, leaf_size, true, task_cutoff);
    build_rec(tris, centroids, right, mid, right_count, leaf_size, true, task_cutoff);
    #pragma omp taskwait
    return;
  }
#endif
  build_rec(tris, centroids, left, first, left_count, leaf_size, false, task_cutoff);
  build_rec(tris, centroids, right, mid, right_count, leaf_size, false, task_cutoff);
}

bool BVH::intersect(const Ray& r, const std::vector<Triangle>& tris, Hit& hit) const {
  if (nodes.empty()) return false;
  bool found = false;
  int stack[64];
  int sp = 0;
  stack[sp++] = 0;
  while (sp > 0) {
    const BVHNode& node = nodes[stack[--sp]];
    if (!node.box.intersect(r, kEps, hit.t)) continue;
    if (node.left < 0) {
      for (int i = node.first; i < node.first + node.count; i++) {
        if (::intersect(r, tris[tri_index[i]], hit)) {
          hit.tri_id = tri_index[i];
          found = true;
        }
      }
    } else {
      stack[sp++] = node.right;
      stack[sp++] = node.left;
    }
  }
  return found;
}

int BVH::depth() const { return nodes.empty() ? 0 : depth_rec(0); }

int BVH::depth_rec(int node) const {
  if (nodes[node].left < 0) return 1;
  return 1 + std::max(depth_rec(nodes[node].left), depth_rec(nodes[node].right));
}
