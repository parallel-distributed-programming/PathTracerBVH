CXXFLAGS ?= -O3 -Wall
OMPFLAGS ?= -fopenmp

sources := bvh.cc geometry.cc image.cc main.cc material.cc render.cc scene.cc
serial_objects := $(sources:%.cc=build/serial/%.o)
omp_objects := $(sources:%.cc=build/omp/%.o)
test_sources := tests/bvh_test.cc src/bvh.cc src/geometry.cc src/scene.cc

ifeq ($(OPENMP),1)
pt_objects := $(omp_objects)
pt_ompflags := $(OMPFLAGS)
else
pt_objects := $(serial_objects)
pt_ompflags :=
endif

.PHONY: all openmp test test-serial test-openmp clean FORCE
all: pt
openmp: pt_omp

# Relink pt so switching OPENMP never leaves the previous mode's executable.
pt: $(pt_objects) Makefile FORCE
	$(CXX) $(CXXFLAGS) $(pt_ompflags) $(LDFLAGS) -o $@ $(pt_objects) $(LDLIBS)

FORCE:

pt_omp: $(omp_objects) Makefile
	$(CXX) $(CXXFLAGS) $(OMPFLAGS) $(LDFLAGS) -o $@ $(omp_objects) $(LDLIBS)

build/serial/%.o: src/%.cc Makefile | build/serial
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) -MMD -MP -c $< -o $@

build/omp/%.o: src/%.cc Makefile | build/omp
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(OMPFLAGS) -MMD -MP -c $< -o $@

build/serial build/omp:
	mkdir -p $@

build/serial/bvh_test: $(test_sources) $(wildcard src/include/*.h) Makefile | build/serial
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(test_sources) $(LDFLAGS) $(LDLIBS) -o $@

build/omp/bvh_test: $(test_sources) $(wildcard src/include/*.h) Makefile | build/omp
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(OMPFLAGS) $(test_sources) $(LDFLAGS) $(LDLIBS) -o $@

test: test-serial test-openmp

test-serial: build/serial/bvh_test
	./build/serial/bvh_test

test-openmp: build/omp/bvh_test
	OMP_DYNAMIC=false ./build/omp/bvh_test

clean:
	$(RM) -r build pt
	$(RM) pt_omp

-include $(serial_objects:.o=.d) $(omp_objects:.o=.d)
