# BVH construction measurements on ARM Neoverse-N2

These are historical measurements of the renderer before MIS and smooth shading.
The measured construction sources are preserved in commit
[`7dbddce`](https://github.com/parallel-distributed-programming/PathTracerBVH/tree/7dbddcec1dd558de0b4a64b23f0ca9685bb41215).
Use that revision in a separate checkout to reproduce this experiment and its
`88c317a` image comparisons. For current integration checks, compare against the
current pre-change `main` renderer with the same compiler and settings; its
Cornell-box images intentionally differ from the historical reference.

These measurements were run with AI assistance on the ARM Neoverse-N2 execution environment. The later [Miyabi-C retest](bvh-miyabi-results.md) is reported separately. [Raw samples, summaries and measured source hashes](../bench/results/arm-neoverse-n2-20261201/) are included in the repository.

## Method

- Base revision: `af4049c1bae16719848907e3b42590891a20ac90`, with the OpenMP BVH implementation before later renderer/build integration. The measured source hashes describe that snapshot.
- GCC 15.2.0, `-std=c++17 -O3 -Wall -Wextra -fopenmp` for both original and modified benchmark binaries.
- Process CPU affinity 0–15; `OMP_PROC_BIND=close`, `OMP_PLACES=cores`, `OMP_DYNAMIC=FALSE`.
- Scene 1; 4 triangles per leaf. One warmup and five measured fresh-tree builds per configuration.
- 68 configurations and 340 samples; configuration order shuffled using seed 20261201.
- Complete BVH build time includes allocation; geometry generation and rendering are excluded.
- The reported thread-team size is an untimed probe. Inputs at or below the cutoff use the serial path.

## Fixed cutoff 2048

| Detail | Triangles | Original serial ms | New serial ms | OpenMP 8 threads ms | OpenMP 16 threads ms | 16-thread speedup vs original |
|---|---:|---:|---:|---:|---:|---:|
| 3 | 3,852 | 0.760 | 0.752 | 0.444 | 0.534 | 1.42x |
| 5 | 61,452 | 16.439 | 16.415 | 3.790 | 3.555 | 4.62x |
| 6 | 245,772 | 73.358 | 73.570 | 14.252 | 10.873 | 6.75x |
| 7 | 983,052 | 336.813 | 341.286 | 69.124 | 53.003 | 6.35x |

## Cutoff sweep

For D7, the fastest median among the tested configurations was 46.745 ms with 16 threads and cutoff 8192, or 7.21x relative to the original serial median of 336.813 ms. This is the best observed tuning result, not the fixed-default result or a promise for other machines. Raw min/max samples are retained.

At D3 and cutoff 2048, the root partitions only 3,852 triangles into two subtrees below the task cutoff. Most construction therefore has only two independent recursive branches; additional threads add overhead. Large inputs expose more tasks, while top-level scanning and partitioning still limit scaling. This explanation follows the task structure; the timings alone do not isolate every overhead.

## Validation

- Serial: 45 input/leaf-size combinations, 6,170 ray checks, 10 invalid-option checks.
- OpenMP: 45 serial baselines, 1,440 parallel builds, 203,610 ray checks and 8 invalid-option checks.
- Thread counts 1/2/4/8, cutoffs 1/32/2048/1000000, leaf sizes 1/3/4/7/8.
- Serial/parallel node fields and triangle indices match exactly. Brute force uses the same primitive intersection routine.
- 27 render configurations across three scenes match reference 88c317a in image checksum, ray count and PPM bytes; six invalid CLI cases are rejected.
- AddressSanitizer and UndefinedBehaviorSanitizer passed the full OpenMP test matrix with `ASAN_OPTIONS=detect_leaks=0`. LeakSanitizer could not run under the environment ptrace; leak checking is not claimed.

## Reproduce

```sh
make -j4 all openmp
make test
bvh_reference_dir=$(mktemp -d)
git archive 88c317a91d5e7869f078874d3b87079432821742 | tar -xf - -C "$bvh_reference_dir"
make -C "$bvh_reference_dir" -j4
python3 tests/render_regression.py --repo . --output-dir /tmp/bvh-render-checks \
  --reference-exe "$bvh_reference_dir/pt"
taskset -c 0-15 python3 bench/run_bvh_benchmark.py --repo . \
  --output-dir /tmp/bvh-benchmark-new --details 3,5,6,7 --threads 1,2,4,8,16 \
  --cutoffs 512,2048,8192 --repeats 5 --warmups 1
```

Choose CPU IDs allowed by your own machine. Record a new output directory for each run; existing benchmark results are not overwritten.

Use the same compiler and flags for the reference and current render executables.
Without `--reference-exe`, the render script compares only the current serial and
OpenMP executables (24 configurations), rather than the 27 configurations that
include the original reference. For the benchmark, the runner applies identical
flags to both versions and accepts `--cxx` to select the compiler.
