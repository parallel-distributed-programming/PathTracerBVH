# PathTracerBVH

A C++17 Monte Carlo path tracer with a bounding volume hierarchy for triangle meshes. It includes two Cornell box scenes and a furnace test.

## Build and run

From the repository root, use GNU Make and a C++17 compiler.

```sh
make -j
./pt -w 256 -h 256 -s 64 -S 1 -o image.ppm
```

Run `./pt -S 2 -D 3` for the furnace test. Its maximum pixel error should be zero. Use `make clean` to remove the executable and build files.

## OpenMP BVH construction

`make` builds the serial executable `pt`. The separate `make openmp` target
builds `pt_omp`, enabling both BVH construction and the existing parallel
renderer. Serial and OpenMP object files are stored separately:

```sh
make -j4 all openmp
OMP_NUM_THREADS=8 OMP_DYNAMIC=false ./pt_omp -S 1 -D 7 -b omp -c 2048 -w 32 -h 32 -s 16 -o image.ppm
```

The existing `make OPENMP=1` entry point is also supported: it builds the
OpenMP version as `pt`. A subsequent plain `make` restores the serial `pt`
without requiring `make clean`; the executable is relinked from the selected
object directory. `pt_omp` remains the separate OpenMP executable.

```sh
make -j4 OPENMP=1
OMP_NUM_THREADS=8 ./pt -b omp -S 1 -w 32 -h 32 -s 16 -o image.ppm
make -j4
```

`OMPFLAGS` defaults to `-fopenmp` and is independent of `CXXFLAGS`; other
compilers can use their own flag, such as `OMPFLAGS=-mp` for nvc++. Use
`make clean` when changing the compiler or other compilation flags.

`-b serial|omp` selects the BVH builder. It defaults to `serial` in a serial
build and `omp` in an OpenMP build, including `make OPENMP=1`'s `pt`.
`-c N` sets the task cutoff in triangles (default 2048); subtrees at or below
this size use ordinary serial recursion. Selecting `-b serial` in an OpenMP
executable still uses the parallel renderer. A serial executable rejects
`-b omp`. The renderer schedules rows dynamically with a chunk size of one.
The output separates scene generation, BVH construction and rendering time.

Construction preserves the median split, triangle-index order and flat preorder
node layout. Node storage is allocated before tasks begin, and each task writes
only its own node and triangle-index ranges. See [the implementation and data contract](docs/openmp-bvh.md).

```sh
make -j4 all openmp test
python3 tests/render_regression.py --repo . --output-dir /tmp/bvh-render-checks
python3 bench/run_bvh_benchmark.py --repo . --output-dir bench-results \
  --details 3,5,6,7 --threads 1,2,4,8,16 --cutoffs 512,2048,8192 --repeats 5 --warmups 1
```

The benchmark compares the original serial builder, the new serial path and the
OpenMP path using identical geometry and compiler flags. It times only complete
BVH build calls, including allocation, and saves raw samples and environment metadata.
The reference revision must exist in the local Git history; shallow checkouts may
need `git fetch --unshallow` first. Use the reported actual thread counts when
interpreting results, especially for inputs below the task cutoff.
Above the cutoff, the reported team size is probed in an untimed parallel region
with dynamic adjustment disabled; it is not sampled inside the timed builder.
Inputs at or below the cutoff are built serially and report one thread.

The rendering command above compares the current serial and OpenMP executables.
Pass `--reference-exe /path/to/original/pt` to include the original renderer
built from commit `88c317a`. See [the Miyabi-C measurements](docs/bvh-miyabi-results.md)
for the completed experiment, validation results and reproduction details.

Implementation files are in `src/`, and headers are in `src/include/`. See the [assignment and command-line options](src/problem.md).

![Preview of the Cornell box with triangle meshes](preview_scene1.png)
