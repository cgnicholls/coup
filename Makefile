# make        builds the programs in build/
# make test   checks the rules against an independent simulation, and the search against theory
CXXFLAGS = -std=c++17 -O3 -march=native -ffast-math -Wall -Wextra -pthread
PROGRAMS = play openings exploit tournament selfplay

# On Intel servers: 512-bit registers, and matrix instructions (AMX) for the network
ifneq ($(shell grep -c amx_bf16 /proc/cpuinfo 2>/dev/null),0)
CXXFLAGS += -mamx-tile -mamx-bf16
endif
ifneq ($(findstring clang,$(shell $(CXX) --version 2>/dev/null)),clang)
ifneq ($(shell grep -c avx512f /proc/cpuinfo 2>/dev/null),0)
CXXFLAGS += -mprefer-vector-width=512
endif
endif

all: $(PROGRAMS:%=build/%)

build/%: src/%.cpp $(wildcard src/*.hpp)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -o $@

build/test_%: tests/%.cpp $(wildcard src/*.hpp)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -o $@

test: build/test_rules build/test_search build/test_network
	python3 tests/rules.py
	build/test_search strategy.bin
	@python3 -c "import torch" 2>/dev/null && python3 tests/network.py || echo "(tests/network.py needs PyTorch)"

clean:
	rm -rf build

.PHONY: all clean test
