# Shared by the Linux receiver and the standalone FFTW profile benchmark.
CC ?= cc
CXXFLAGS ?= -O3 -Wall -Wextra -std=gnu++17
CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?=

# "default" retains the original local build and output path.
PROFILE ?= default
LTO ?= 0
ifneq ($(words $(PROFILE)),1)
$(error Select one PROFILE)
endif
ifeq ($(filter default portable native,$(PROFILE)),)
$(error PROFILE must be default, portable or native)
endif
ifeq ($(LTO),1)
PROFILE_LTO := -flto
else ifneq ($(LTO),0)
$(error LTO must be 0 or 1)
endif
BUILD_DIR := build$(if $(filter-out default,$(PROFILE)),-$(PROFILE))$(if $(filter 1,$(LTO)),-lto)
TARGET_ARCH := $(firstword $(subst -, ,$(shell $(CXX) -dumpmachine)))
ifeq ($(PROFILE),native)
PROFILE_FLAGS := -O3 -march=native -mtune=native
ifeq ($(TARGET_ARCH),x86_64)
PROFILE_FLAGS += -ffp-contract=off
# The clock kernel deliberately uses non-fused intrinsics. GCC intrinsic
# headers compiled for FMA cannot inline into its target("avx2,no-fma").
CLOCK_TARGET_FLAGS := -mno-fma
$(BUILD_DIR)/components/dvbt2/dsp/clock_correct.o: private override CXXFLAGS += $(CLOCK_TARGET_FLAGS)
endif
endif
PROFILE_FLAGS += $(PROFILE_LTO)
override LDFLAGS += $(PROFILE_LTO)
override CFLAGS += $(PROFILE_FLAGS)
override CXXFLAGS += $(PROFILE_FLAGS)

.PHONY: build-config
build-config:
	@echo "Profile $(PROFILE), LTO $(LTO), target $$($(CXX) -dumpmachine), directory $(BUILD_DIR)"
	@echo "CC $(CC) $(CPPFLAGS) $(CFLAGS)"
	@echo "CXX $(CXX) $(CPPFLAGS) $(CXXFLAGS)"
	@echo "LDFLAGS $(LDFLAGS), LDPC helper flags $(LDPC_HOST_FLAGS)"
	@echo "Clock-specific flags $(CLOCK_TARGET_FLAGS)"
	@awk '/^(flags|Features)[[:space:]]*:/ {printf "Host SIMD:"; for(i=3;i<=NF;i++) if ($$i ~ /^(sse2|sse4_[12]|avx|avx2|fma|avx_vnni|avx512f|asimd|neon)$$/) printf " %s", $$i; print ""; exit}' /proc/cpuinfo
	@set -e; temp=$$(mktemp -d); trap 'rm -rf "$$temp"' EXIT; \
	printf '%s\n' 'int api(void) { return 0; }' | $(CC) $(CPPFLAGS) $(CFLAGS) -x c -c -o "$$temp/probe.o" -; \
	printf '%s\n' 'extern "C" int api(); int main() { return api(); }' | $(CXX) $(CPPFLAGS) $(CXXFLAGS) -x c++ - -x none "$$temp/probe.o" $(LDFLAGS) -o "$$temp/probe"
	@$(CXX) $(CPPFLAGS) $(CXXFLAGS) -dM -E -x c++ /dev/null | awk '$$2 ~ /^__(SSE2|SSE4_1|SSE4_2|AVX|AVX2|FMA|AVXVNNI|AVX512F)__$$/ || $$2 ~ /^__ARM_NEON(__)?$$/ {print "  target ISA " $$2}'

$(BUILD_DIR)/bench_bandfilter: dev/bench_bandfilter.c src/iq_bandfilter.c src/wbfm_splatter.c src/iq_bandfilter.h src/wbfm_splatter.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FILTER_CFLAGS) -Isrc $(filter %.c,$^) -o $@ $(LDFLAGS) $(FILTER_LIBS) -lm

FILTER_CFLAGS := $(shell pkg-config --cflags fftw3f)
FILTER_LIBS := $(shell pkg-config --libs fftw3f)

$(BUILD_DIR):
	mkdir -p $@
