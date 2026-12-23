# make        builds the programs in build/
# make test   checks the rules against an independent simulation, and the search and the network
# make web    builds the browser game in build/web (needs Clang for WebAssembly: pip install ziglang)
PROGRAMS = play openings exploit tournament selfplay
NATIVE = $(if $(filter arm64 aarch64,$(shell uname -m)),-mcpu=native,-march=native)
CXXFLAGS = -std=c++17 -O3 $(NATIVE) -ffast-math -Wall -Wextra -pthread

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

WASM_CXX = python3 -m ziglang c++ -target wasm32-wasi

web: web/* src/*.hpp strategy.bin
	@mkdir -p build/web
	$(WASM_CXX) -std=c++17 -O3 -msimd128 -ffast-math -fno-exceptions -fno-rtti -DLANES=1 -Dthread_local= -mexec-model=reactor -Wl,--strip-all web/wasm.cpp -o build/web/coup.wasm
	cp web/*.html web/*.js strategy.bin build/web
	@echo "now: python3 -m http.server -d build/web, and open http://localhost:8000"

clean:
	rm -rf build

.PHONY: all clean test web
