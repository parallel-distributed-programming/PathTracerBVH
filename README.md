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

### Presentation benchmark baseline

The remote tag `presentation-2026-12` points to commit
`d52782b326aac88b9745d782244fb262c331f31d`, before MIS and smooth shading.
The presentation's rays per path, timings, checksum and 11.9x speedup refer to
that renderer and its original measurement settings. To inspect this version
in a separate checkout:

```sh
git fetch origin tag presentation-2026-12
git worktree add --detach ../PathTracerBVH-presentation presentation-2026-12
```

Rebuild there with the original compiler/flags and repeat the original commands
on comparable hardware to reproduce the measurements. Benchmarks of the new
renderer must be rerun and reported separately; the old timings and speedup
must not be presented as measurements of MIS or smooth shading.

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

### Direct lighting with MIS

Diffuse surfaces combine one area-light sample (next-event estimation) with the
BSDF continuation sample using the power heuristic (beta = 2). Emissive triangles
are selected proportional to area; their winding defines the emitting side. Camera
and mirror/glass paths retain full emitter contributions on that side. Analytic
sphere emitters and the background use BSDF sampling only. Scenes without triangle
lights skip NEE and consume the same random samples as before.

`Scene::build_lights()` prepares the read-only light CDF at scene construction;
call it again after changing triangle geometry or emissive materials. The BSDF
helpers use incoming directions pointing toward the surface, as `sample_bsdf()`
does. Delta materials have zero finite evaluation/PDF for NEE directions.

Ray statistics now include visibility rays. Cornell-box checksums and ray counts
therefore change, while serial and OpenMP renders remain identical at the same
settings. NEE respects the existing maximum path depth, and the background is not
MIS-weighted because it has no competing light sampler. Triangle emission is
consistently one-sided, including camera and specular hits; the old BSDF-only
renderer treated emitters as two-sided.

The following sampling and statistical results were obtained with
`tests/check_mis.cc`; build and run commands are listed under Regression tests.

Validation of the initial MIS implementation, before smooth shading (g++ 15.2.0, CUDA 12.4):

- `make clean && make OPENMP=1 -j4`, `make -j4`, and `make CUDA=1 -j4`
  passed without compiler warnings.
- Scene 1, `-D 3 -w 128 -h 128 -s 16`: serial and OpenMP with 1/4 threads
  produced byte-identical PFM files, checksum `254ff5e229b8fd42`, and
  `rays=1475142`.
- `make CUDA=1 OPENMP=1 -j4` also passed, with the same Scene 1 PFM.
  The existing GPU BVH regression passed 2145 scene rays plus batch-boundary
  and edge-case checks on the device.
- `./pt -S 2 -D 3`: furnace error `0.000e+00`.
  CUDA build smoke test at 32x32, 16 spp also gave zero furnace error.
- The focused test uses 200,000 independent path seeds and an independent area
  integral. Reference direct radiance was `0.71836962`; MIS gave
  `0.71834128` (standard error `0.00029371`), with variance `0.01055` times
  the BSDF-only estimator. It also checks roulette, sample frequencies and
  barycentrics, delta materials, front/back emission, occlusion, unsampled
  sphere emitters, empty light lists, and path-depth limits.
- Scene 0, 32x32, 8192 spp: mean RGB was
  `(0.463786, 0.433731, 0.400906)` for MIS and
  `(0.463716, 0.433651, 0.400831)` for BSDF-only with matching one-sided
  emission. At 16 spp, RMSE against the 8192-spp MIS reference was
  `0.091527` for MIS and `0.185716` for BSDF-only (about 51% lower).
  These finite-sample checks support convergence; they do not prove unbiasedness.

For the BSDF comparison, export commit `84b2eed` into a temporary directory,
then replace its unconditional `radiance += throughput * m.emission;` with
`if (m.type != MaterialType::Light || dot(hit.n, -r.d) > 0.0) radiance += throughput * m.emission;`
before building with `make OPENMP=1 -j4`. This aligns only the emitter sidedness.
Without that adjustment the original mean RGB is
`(0.477654, 0.446843, 0.413271)`: its back-side emission changes the target image.
Render both executables with `-S 0 -w 32 -h 32 -s 8192 -p reference.pfm`,
then compare their 16-spp renders using `-r` with the MIS reference file.

### Smooth triangle shading

Icosphere meshes interpolate radial vertex normals at the closest hit. Vertex
normals live in `Scene::tri_normals`, indexed alongside `triangles`; `Triangle`
and the GPU upload arrays keep their original layout. Quads retain flat normals.
Manually supplied triangles with missing or zero vertex normals use geometric
shading. Keep the normals array aligned when changing a scene's triangles.

`Hit::gn` is the geometric normal; `Hit::n` becomes the interpolated shading
normal after `Scene::intersect()`. Raw CPU/GPU BVH queries return both normals
as geometric, plus the closest triangle index and barycentric coordinates.
GPU queries do not upload or interpolate the separate vertex-normal array.

Material overloads accept both normals, with the original signatures retained
for flat shading. Geometry determines glass inside/outside and the permitted
reflection/transmission hemisphere. Diffuse samples that cross the geometric
surface are folded back. Both preimage densities are included in the PDF, and
NEE evaluates the matching diffuse response with the geometric cosine; this
keeps MIS consistent with the sampler and maintains unit-albedo furnace energy.
This is an energy-preserving shading approximation, not a replacement for more
mesh subdivisions or a general physically reciprocal shading-normal model.
Continuation and visibility rays use geometric-normal offsets to avoid grazing
self-intersections. Emission and light-area PDFs always use geometric normals.

The focused smooth-shading checks use `tests/check_smooth.cc`; build and run
commands are listed under Regression tests.

Validation (g++ 15.2.0, CUDA 12.4):

- CPU/OpenMP and CUDA + OpenMP builds pass without warnings. The original
  `tests/shared_geometry.cu`, `tests/gpu_bvh_upload.cu`, and
  `tests/gpu_bvh_intersection.cu` pass unchanged on the GPU. Additional device
  checks compare geometric normals, barycentrics and closest triangle IDs.
- `./pt -S 2 -D 3`: furnace maximum error `0.000e+00`.
- Scene 1, 256x256, 16 spp: OpenMP with 1/4 threads gives identical PFM bytes,
  checksum `cb7dd4b6e324cc65` and `rays=5898554`.
- Scene 1, detail 3, 256x256, 64 spp: mean RGB
  `(0.463773, 0.433837, 0.401005)`. At the same settings analytic Scene 0
  gives `(0.463778, 0.433825, 0.401028)`, with inter-image RMSE `0.015629`.
  These noisy renders compare appearance; they are not an unbiasedness proof.
- The focused checks cover triangle size, normal interpolation, closest-hit
  identity, analytic-sphere overrides, missing normals, winding and hemisphere
  safety. A tilted diffuse PDF integrates to `0.99999997`; its cosine moment
  is `0.43292686`, versus `0.43325451` from 200,000 samples. The existing MIS
  integral and roulette checks also pass.

Smooth shading changes reflections, not the triangle silhouette. More geometry
is still needed if coarse mesh outlines are visible.

### Regression tests

Test sources are tracked in `tests/`. From the repository root, run the CPU
checks using a C++17 compiler (no CUDA toolkit or GPU required):

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Werror -Isrc/include tests/check_mis.cc \
  src/bvh.cc src/scene.cc src/material.cc src/render.cc -o /tmp/check-mis
/tmp/check-mis
g++ -std=c++17 -O2 -Wall -Wextra -Werror -Isrc/include tests/check_smooth.cc \
  src/scene.cc src/bvh.cc src/material.cc -o /tmp/check-smooth
/tmp/check-smooth
```

The CUDA checks require nvcc and a compatible NVIDIA GPU:

```sh
nvcc -std=c++17 -Isrc/include tests/shared_geometry.cu -o /tmp/shared_geometry
/tmp/shared_geometry
nvcc -std=c++17 -Isrc/include tests/gpu_bvh_upload.cu \
  src/gpu_bvh.cu src/bvh.cc src/geometry.cc -o /tmp/gpu_bvh_upload
/tmp/gpu_bvh_upload
nvcc -std=c++17 -O3 --fmad=false -Isrc/include tests/gpu_bvh_intersection.cu \
  src/gpu_bvh.cu src/bvh.cc src/geometry.cc src/scene.cc src/material.cc \
  -o /tmp/gpu_bvh_intersection
/tmp/gpu_bvh_intersection
```

These assert-based checks must be compiled without `-DNDEBUG`. The upload test
returns exit status 77 when no CUDA device is available; the other CUDA tests
require an operational device. The checks cover shared math/geometry, buffer
ownership and upload round trips, and CPU/GPU intersections including geometric
normals, barycentrics and triangle IDs. The tests directory is not ignored, so
future test sources can be versioned there as well.
