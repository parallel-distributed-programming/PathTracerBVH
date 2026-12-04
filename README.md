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

Run `make clean` whenever you switch between the serial and the OpenMP
build: make does not rebuild when only the options change. The OpenMP flag
is in `OMPFLAGS` (default `-fopenmp`), so setting `CXXFLAGS` does not drop
it, and other compilers can use their own flag, e.g. `OMPFLAGS=-mp` for nvc++.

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

Implementation files are in `src/`, and headers are in `src/include/`. See the [assignment and command-line options](src/problem.md).

![Preview of the Cornell box with triangle meshes](preview_scene1.png)
