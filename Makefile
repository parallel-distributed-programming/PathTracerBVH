CXXFLAGS ?= -O3 -Wall
OMPFLAGS ?= -fopenmp
NVCC ?= nvcc
# Match the CPU baseline at shared triangle edges.
NVCCFLAGS ?= -O3 --fmad=false
CUDA_ARCH ?=
# CUDA builds compile their host objects with nvcc's default host compiler, so
# they link with nvcc (nvc++ objects need NVHPC runtime libraries). The host
# code must round like the device (--fmad=false): aarch64 compilers such as GCC
# on Grace contract a*b+c into FMA by default.
CUDA_HOST_CXX ?= g++
CUDA_HOSTFLAGS ?= -ffp-contract=off
cuda_arch_flags := $(if $(CUDA_ARCH),-arch=$(CUDA_ARCH))

sources := bvh.cc geometry.cc image.cc main.cc material.cc render.cc scene.cc
serial_objects := $(sources:%.cc=build/serial/%.o)
omp_objects := $(sources:%.cc=build/omp/%.o)
cuda_serial_objects := $(sources:%.cc=build/cuda-serial/%.o)
cuda_omp_objects := $(sources:%.cc=build/cuda-omp/%.o)
test_sources := tests/bvh_test.cc src/bvh.cc src/geometry.cc src/scene.cc
host_config_vars := CXX CXXFLAGS CPPFLAGS LDFLAGS LDLIBS
cuda_config_vars := NVCC NVCCFLAGS CUDA_ARCH CUDA_HOST_CXX CUDA_HOSTFLAGS CPPFLAGS LDFLAGS LDLIBS

ifeq ($(OPENMP),1)
pt_objects := $(omp_objects)
pt_cuda_objects := $(cuda_omp_objects)
pt_ompflags := $(OMPFLAGS)
else
pt_objects := $(serial_objects)
pt_cuda_objects := $(cuda_serial_objects)
pt_ompflags :=
endif
ifeq ($(CUDA),1)
target := pt-cuda
else
target := pt
endif

# Quote recorded flags as literal shell arguments, including spaces and quotes.
shell_quote = '$(subst ','"'"',$(1))'

.PHONY: all openmp test test-serial test-openmp clean FORCE
all: $(target)
openmp: pt_omp

pt: $(pt_objects) Makefile build/pt-config
	$(CXX) $(CXXFLAGS) $(pt_ompflags) $(LDFLAGS) -o $@ $(pt_objects) $(LDLIBS)

pt_omp: $(omp_objects) Makefile build/omp/config
	$(CXX) $(CXXFLAGS) $(OMPFLAGS) $(LDFLAGS) -o $@ $(omp_objects) $(LDLIBS)

pt-cuda: $(pt_cuda_objects) build/cuda/gpu_bvh.o Makefile build/pt-cuda-config
	$(NVCC) -std=c++17 $(NVCCFLAGS) $(cuda_arch_flags) -ccbin=$(CUDA_HOST_CXX) $(addprefix -Xcompiler=,$(pt_ompflags)) $(LDFLAGS) -o $@ $(pt_cuda_objects) build/cuda/gpu_bvh.o -lcudart $(LDLIBS)

build/serial/%.o: src/%.cc Makefile build/serial/config | build/serial
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) -MMD -MP -c $< -o $@

build/omp/%.o: src/%.cc Makefile build/omp/config | build/omp
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(OMPFLAGS) -MMD -MP -c $< -o $@

# CUDA builds keep separate host objects, so plain `pt` keeps its checksums.
build/cuda-serial/%.o: src/%.cc Makefile build/cuda-serial/config | build/cuda-serial
	$(CUDA_HOST_CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(CUDA_HOSTFLAGS) -MMD -MP -c $< -o $@

build/cuda-omp/%.o: src/%.cc Makefile build/cuda-omp/config | build/cuda-omp
	$(CUDA_HOST_CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(OMPFLAGS) $(CUDA_HOSTFLAGS) -MMD -MP -c $< -o $@

build/cuda/gpu_bvh.o: src/gpu_bvh.cu Makefile build/cuda/config | build/cuda
	$(NVCC) -std=c++17 $(NVCCFLAGS) $(cuda_arch_flags) -ccbin=$(CUDA_HOST_CXX) $(addprefix -Xcompiler=,$(CUDA_HOSTFLAGS)) -Isrc/include $(CPPFLAGS) -MMD -MP -c $< -o $@

# Only replace a stamp when its configuration changes, preserving no-op builds.
build/serial/config build/omp/config build/cuda-serial/config build/cuda-omp/config: FORCE
	@mkdir -p $(@D)
	@printf '%s\n' $(foreach var,$(host_config_vars),$(call shell_quote,$(var)=$($(var)))) $(call shell_quote,OMPFLAGS=$(if $(findstring omp/,$@),$(OMPFLAGS))) $(if $(findstring cuda-,$@),$(call shell_quote,CUDA_HOST_CXX=$(CUDA_HOST_CXX)) $(call shell_quote,CUDA_HOSTFLAGS=$(CUDA_HOSTFLAGS))) > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

build/cuda/config: FORCE
	@mkdir -p $(@D)
	@printf '%s\n' $(foreach var,$(cuda_config_vars),$(call shell_quote,$(var)=$($(var)))) > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

# The selected host mode can change even when both object sets already exist.
build/pt-config build/pt-cuda-config: FORCE
	@mkdir -p $(@D)
	@printf '%s\n' 'OPENMP=$(if $(filter 1,$(OPENMP)),1,0)' $(foreach var,$(host_config_vars),$(call shell_quote,$(var)=$($(var)))) $(call shell_quote,OMPFLAGS=$(pt_ompflags)) $(if $(findstring cuda,$@),$(foreach var,$(cuda_config_vars),$(call shell_quote,$(var)=$($(var))))) > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

build/serial build/omp build/cuda build/cuda-serial build/cuda-omp:
	mkdir -p $@

build/serial/bvh_test: $(test_sources) $(wildcard src/include/*.h) Makefile build/serial/config | build/serial
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(test_sources) $(LDFLAGS) $(LDLIBS) -o $@

build/omp/bvh_test: $(test_sources) $(wildcard src/include/*.h) Makefile build/omp/config | build/omp
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(OMPFLAGS) $(test_sources) $(LDFLAGS) $(LDLIBS) -o $@

test: test-serial test-openmp

test-serial: build/serial/bvh_test
	./build/serial/bvh_test

test-openmp: build/omp/bvh_test
	OMP_DYNAMIC=false ./build/omp/bvh_test

FORCE:

clean:
	$(RM) -r build pt pt_omp pt-cuda

-include $(serial_objects:.o=.d) $(omp_objects:.o=.d) $(cuda_serial_objects:.o=.d) \
  $(cuda_omp_objects:.o=.d) build/cuda/gpu_bvh.d
