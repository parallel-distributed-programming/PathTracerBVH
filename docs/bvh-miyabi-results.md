# BVH construction on Miyabi-C

These are historical measurements of the renderer before MIS and smooth shading.
The measured construction sources are preserved in commit
[`7dbddce`](https://github.com/parallel-distributed-programming/PathTracerBVH/tree/7dbddcec1dd558de0b4a64b23f0ca9685bb41215).
Use that revision in a separate checkout to reproduce this experiment and its
`88c317a` image comparisons. For current integration checks, compare against the
current pre-change `main` renderer with the same compiler and settings; its
Cornell-box images intentionally differ from the historical reference.

The OpenMP builder was retested on Miyabi-C on December 2, 2026. For Scene 1 D7
(983,052 triangles), 16 threads with the default task cutoff of 2048 reduced
construction time from **464.94 ms to 65.87 ms**, a **7.06x speedup** over the
original serial builder on the same machine.

## Environment and method

- PBS job `4366417.opbs`, `lecture-c`, completed with exit status 0.
- Intel Xeon CPU Max 9480; GCC 11.4.1; C++17, `-O3 -Wall -Wextra -fopenmp`
  for both original and modified benchmark executables.
- One 112-core compute node was allocated; the benchmark used 16 physical cores
  on socket 0. CPU 0–13 belong to NUMA node 0; CPU 14–15 belong to NUMA node 1.
- `OMP_PROC_BIND=close`, `OMP_PLACES=cores`, `OMP_DYNAMIC=FALSE`. The driver
  explicitly sets each requested thread count; the inherited `OMP_NUM_THREADS`
  value does not select the team size for the experiment.
- Scene 1, four triangles per leaf. Details 3/5/6/7, threads 1/2/4/8/16,
  cutoffs 512/2048/8192, plus original and revised serial baselines.
- One warmup and five measured builds per configuration: **68 configurations,
  340 samples**. Configuration order was shuffled with seed 20261201.
- Time covers the entire `BVH::build`, including allocation and internal
  initialization/cleanup. It excludes geometry generation, rendering, output,
  and final BVH object destruction. Cache and allocator state are warmed.
- `actual_threads` is a separate untimed runtime-team probe. An input no larger
  than the cutoff uses the serial path; D3/cutoff 8192 is such a case.

The measured baseline is `af4049c1bae16719848907e3b42590891a20ac90`, with the
OpenMP BVH changes applied. These measurements predate integration of the later
renderer/build changes through `d5a62d3`. The benchmark driver, runner, BVH,
geometry and scene sources are unchanged by that integration; render correctness
was checked again after integration. Exact measured hashes are recorded in the
[environment summary](../bench/results/miyabi-c-20261202/environment.json).

## Fixed cutoff 2048

All times are medians in milliseconds. Speedup uses this run's original serial
median, not the earlier ARM machine's baseline.

| Detail | Triangles | Original serial ms | OpenMP 16 threads ms | Speedup |
| --- | ---: | ---: | ---: | ---: |
| 3 | 3,852 | 1.156 | 0.691 | 1.67x |
| 5 | 61,452 | 23.182 | 4.021 | 5.76x |
| 6 | 245,772 | 100.793 | 14.629 | 6.89x |
| 7 | 983,052 | 464.941 | 65.872 | **7.06x** |

![Miyabi-C fixed-cutoff scaling](figures/miyabi_scaling.png)

## Cutoff comparison

At D7 and 16 threads, cutoff 512 had the fastest observed median, **65.665 ms /
7.08x**. This is only 0.314% below the default cutoff's median. The five-sample
ranges overlap: 65.715–66.644 ms for cutoff 2048 and 65.575–71.465 ms for cutoff
512. This experiment does not establish a significant tuning improvement; use
the default-cutoff **7.06x** result as the primary comparison.

![D7 cutoff samples at 16 threads](figures/miyabi_cutoffs.png)

## Correctness

- 1,440 parallel constructions and 203,610 ray checks passed. Node fields and
  triangle-index order match the serial builder exactly. Brute force shares the
  primitive intersection routine.
- All 27 rendering configurations matched the original `88c317a` renderer built
  in this same Miyabi-C environment, including PPM bytes, checksum and ray count.
- Six invalid command-line cases were rejected.
- Sanitizers were not repeated on Miyabi-C; the prior sanitizer results belong
  to the [ARM experiment](bvh-results.md).

These checks do not assert bitwise equality between images produced on different
architectures. The earlier ARM run also used GCC 15.2 rather than GCC 11.4.1, so
cross-platform absolute-time differences cannot be attributed solely to hardware.

## Data and reproduction

- [Raw measured samples](../bench/results/miyabi-c-20261202/raw.csv)
- [Complete configuration summary](../bench/results/miyabi-c-20261202/summary.csv)
- [Environment and source hashes](../bench/results/miyabi-c-20261202/environment.json)
- [Validation summary](../bench/results/miyabi-c-20261202/validation.json)

Use the benchmark and original-reference render commands in
[the reproduction instructions](bvh-results.md#reproduce). Run performance
measurements inside a compute-node allocation, select CPU IDs from the job's
allowed set, and record a fresh output directory. The benchmark requires Git
history containing the baseline revision. A full fetch is needed for a shallow
clone that does not contain it.
