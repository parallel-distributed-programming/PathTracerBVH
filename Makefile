CXXFLAGS ?= -O3 -Wall
OMPFLAGS ?= -fopenmp

omp_flags :=
ifeq ($(OPENMP),1)
omp_flags := $(OMPFLAGS)
endif

sources := bvh.cc geometry.cc image.cc main.cc material.cc render.cc scene.cc
objects := $(sources:%.cc=build/%.o)
target := pt
config_vars := CXX CXXFLAGS CPPFLAGS LDFLAGS LDLIBS omp_flags

ifeq ($(CUDA),1)
NVCC ?= nvcc
# Match the CPU baseline at shared triangle edges.
NVCCFLAGS ?= -O3 --fmad=false
# Optional target architecture, for example sm_86; otherwise use nvcc's default.
CUDA_ARCH ?=
cuda_arch_flags := $(if $(CUDA_ARCH),-arch=$(CUDA_ARCH))
objects += build/gpu_bvh.o
target := pt-cuda
config_vars += NVCC NVCCFLAGS CUDA_ARCH
endif

# Quote recorded flags as literal shell arguments, including spaces and quotes.
shell_quote = '$(subst ','"'"',$(1))'

.PHONY: all clean FORCE
all: $(target)

$(target): $(objects) Makefile build/config
ifeq ($(CUDA),1)
	$(NVCC) -std=c++17 $(NVCCFLAGS) $(cuda_arch_flags) $(addprefix -Xcompiler=,$(omp_flags)) $(LDFLAGS) -o $@ $(objects) -lcudart $(LDLIBS)
else
	$(CXX) $(CXXFLAGS) $(omp_flags) $(LDFLAGS) -o $@ $(objects) $(LDLIBS)
endif

ifeq ($(CUDA),1)
build/gpu_bvh.o: src/gpu_bvh.cu Makefile build/config | build
	$(NVCC) -std=c++17 $(NVCCFLAGS) $(cuda_arch_flags) -Isrc/include $(CPPFLAGS) -MMD -MP -c $< -o $@
endif

build/%.o: src/%.cc Makefile build/config | build
	$(CXX) -Isrc/include $(CPPFLAGS) -std=c++17 $(CXXFLAGS) $(omp_flags) -MMD -MP -c $< -o $@

# Keep the timestamp unchanged for repeated builds with identical settings.
# All objects share this stamp, so changing modes cannot reuse stale objects.
build/config: FORCE | build
	@printf '%s\n' 'CUDA=$(if $(filter 1,$(CUDA)),1,0)' 'OPENMP=$(if $(filter 1,$(OPENMP)),1,0)' $(foreach var,$(config_vars),$(call shell_quote,$(var)=$($(var)))) > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

build:
	mkdir -p $@

FORCE:

clean:
	$(RM) -r build pt pt-cuda

-include $(objects:.o=.d)
