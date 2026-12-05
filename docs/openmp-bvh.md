# OpenMP BVH construction

The CPU builder keeps the original longest-centroid-axis median split and leaf
size. It parallelizes independent subtrees after their parent finishes partitioning
the triangle-index range. The implementation and experiments were prepared with AI
assistance; measurements identify their execution environment separately.

## API and ownership

`BVH::build(triangles, leaf_size)` remains serial. Pass
`BVHBuildOptions{true, task_cutoff}` to request OpenMP construction. An OpenMP-enabled
build is required for that request. Leaf size and task cutoff must both be positive;
invalid options and unsupported index sizes are rejected before changing the tree.

The caller owns the input triangles and must keep them unchanged for the duration
of construction. A BVH object must not be built or traversed concurrently with a
build on that same object. After `build` returns, all tasks have completed and
multiple rendering threads can read it. Separate BVH objects can be built independently.

The CPU and GPU traversal contract is unchanged:

- `nodes[0]` is the root for a nonempty tree; an empty input has no nodes.
- `left` and `right` are indices into the flat node array. A negative `left`
  identifies a leaf; both child indices are `-1` in a leaf.
- A leaf's `first` and `count` select a range in `tri_index`.
- `tri_index` maps back to the unchanged original triangle array, including material IDs.
- Bounds and vertex coordinates retain the existing double precision representation.

A GPU implementation should upload array contents or explicitly convert them to
its device layout, rather than copy a `std::vector` object. CUDA allocation,
upload, traversal kernels and path tracing remain separate modules.

## Node allocation and task scheduling

Median splitting determines child counts before either child is built. The builder
computes the exact subtree node count, allocates the entire node array, then assigns
the left child to `id + 1` and the right child after all of the left subtree's nodes.
This retains the original preorder layout without a shared allocation counter or
concurrent `push_back`. Leaf and internal fields start from their default values.

The node-count calculation uses complete binary-tree levels. At depth `d`, node
occupancies differ by at most one. Find the smallest power-of-two width `w` with
`floor(n / w) <= leaf_size`;
there are `2*w - 1` nodes through that level, plus two children for each remaining
oversized leaf. This is O(log n) per count query and does not require a shared cache.

For a sufficiently large input, one OpenMP team initializes triangle indices and
centroids, then one thread starts the root recursion. Large subtrees dispatch one
child as a task while continuing with the other; `taskwait` completes child work
before returning. Small subtrees use ordinary function calls. The task cutoff
controls scheduling only; the leaf size controls tree shape.

The top-level bounding-box scan and median partition remain serial. Task overhead,
serial initialization/allocation and memory traffic can limit scaling. Keep the
same algorithm and data when assessing parallel speedup.

## Correctness and performance checks

`make test` validates tree invariants, exact serial/parallel node fields and index
order, repeated builds, invalid options and fixed rays against brute force. The
primitive intersection routine is shared by the oracle and BVH traversal, so this
does not independently prove that routine's mathematics. Equal-distance hits may
select any nearest primitive with a matching material and normal.

The existing furnace test remains a smoke test. Use a nonuniform scene and fixed
ray comparisons as well: missed intersections can still produce an all-white
furnace image.

The standalone benchmark excludes scene generation, output and final BVH
destruction, while including all work inside `BVH::build`. Each sample starts from
a fresh BVH and the same original triangle order. Warmup does not flush hardware
caches or reset allocator state. Report original-serial/new-serial/parallel timings
separately, as well as raw samples, actual threads, cutoff, compiler and hardware.

`SceneBuildTimings` optionally reports scene-generation and BVH time to callers.
The scene-generation interval includes preparation of the MIS light distribution.
The command-line total `build` time still covers the entire scene-building call.
