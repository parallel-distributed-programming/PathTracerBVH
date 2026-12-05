# PathTracerBVH

A C++17 Monte Carlo path tracer with a bounding volume hierarchy for triangle meshes. It includes two Cornell box scenes and a furnace test.

## Build and run

From the repository root, use GNU Make and a C++17 compiler.

```sh
make -j
./pt -w 256 -h 256 -s 64 -S 1 -o image.ppm
```

Run `./pt -S 2 -D 3` for the furnace test. Its maximum pixel error should be zero. Use `make clean` to remove the executable and build files.

### OpenMP build

`make OPENMP=1` builds the OpenMP renderer, which renders image rows in
parallel. Set the number of threads with `OMP_NUM_THREADS`:

```sh
make clean && make -j OPENMP=1
OMP_NUM_THREADS=8 ./pt -w 256 -h 256 -s 64 -S 1 -o image.ppm
```

Changing build modes or compiler flags automatically rebuilds the objects.
The OpenMP flag is in `OMPFLAGS` (default `-fopenmp`), so setting `CXXFLAGS`
does not drop it, and other compilers can use their own flag, e.g.
`OMPFLAGS=-mp` for nvc++.

### Benchmarks

```sh
make clean && make -j OPENMP=1
THREADS="1 2 4 8 16" REPS=3 bash scripts/bench.sh -S 1 -D 5 -w 128 -h 128 -s 64 > results.csv
```

`scripts/bench.sh` runs `./pt` for each thread count and repetition and 
prints one CSV row per run: host, OpenMP on/off, threads, scene settings,
build and render time, rays, Mrays/s, checksum, the furnace error for 
scene 2, and RMSE when -r is given.
Every value is read from pt's own output, so a row also shows whether pt was
built with OpenMP.

A summary of each run is printed on screen; the ray count and checksum must match the first run, and any run that differs is marked.

### CUDA BVH intersections

`make CUDA=1` builds `pt-cuda` with nvcc (C++17) and the CUDA runtime.
`GpuBVH::upload()` copies the CPU-built BVH and triangles to the device.
`intersect_rays_gpu()` returns one closest triangle hit per ray; a miss has
`t = kInf` and `material = -1`. The function returns false on a CUDA error
and preserves the previous output. `pt-cuda` still runs the CPU renderer;
the batch interface can be called independently. CUDA builds default to
`--fmad=false` to avoid fused multiply-add rounding changing material selection
for rays exactly on shared triangle edges. The default `make` requires only
a C++17 compiler; it does not invoke nvcc or link the CUDA runtime.

```sh
make -j4                             # CPU: ./pt
make -j4 OPENMP=1                    # CPU with OpenMP: ./pt
make -j4 CUDA=1                      # CUDA batch support: ./pt-cuda
make -j4 CUDA=1 OPENMP=1             # CUDA batch support + OpenMP renderer
```

`NVCC` selects the CUDA compiler; `NVCCFLAGS` supplies its optimization and
floating-point flags (default `-O3 --fmad=false`). Set `CUDA_ARCH`, for example
`make CUDA=1 CUDA_ARCH=sm_86`, to choose the GPU architecture. C++17 and the
project include path are supplied independently of those flags. Host compilation
uses `CXX`, `CPPFLAGS` and `CXXFLAGS`; linking accepts `LDFLAGS` and `LDLIBS`
(the CUDA link uses nvcc, so `LDFLAGS` must be compatible with it).
`make clean` removes both executables and all build products.

Implementation files are in `src/`, and headers are in `src/include/`. See the [assignment and command-line options](src/problem.md).

![Preview of the Cornell box with triangle meshes](preview_scene1.png)
