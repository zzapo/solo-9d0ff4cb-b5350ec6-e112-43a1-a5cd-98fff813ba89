# Build the pulse calibration solver library, bench, service and unit tests.
CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -g -Wall -Wextra -Wno-unused-parameter -fPIC
INC := -Isolver
PORT ?= 8080

LIB := build/libpulse_solver.a
SO := build/libpulse_solver.so

.PHONY: all lib shared bench service unit test e2e clean run-service

all: $(LIB) bench/pulse_bench service/pulse_service service/pulse_guard tests/test_solver

build:
	mkdir -p build

build/pulse_solver.o: solver/pulse_solver.cpp solver/pulse_solver.h | build
	$(CXX) $(CXXFLAGS) $(INC) -c $< -o $@

build/pulse_c.o: solver/pulse_c.cpp solver/pulse_c.h solver/pulse_solver.h | build
	$(CXX) $(CXXFLAGS) $(INC) -c $< -o $@

$(LIB): build/pulse_solver.o build/pulse_c.o
	ar rcs $@ $^

$(SO): build/pulse_solver.o build/pulse_c.o
	$(CXX) $(CXXFLAGS) -shared -fPIC $(INC) -o $@ $^

lib: $(LIB)
shared: $(SO)

bench/pulse_bench: bench/bench.cpp $(LIB)
	$(CXX) $(CXXFLAGS) $(INC) $< $(LIB) -o $@

service/pulse_service: service/server.cpp service/guard_manager.cpp service/guard_manager.h service/http_util.h $(LIB)
	$(CXX) $(CXXFLAGS) $(INC) service/server.cpp service/guard_manager.cpp $(LIB) -o $@

# Linux ELF launcher + detached verifier worker (one binary, two roles).
service/pulse_guard: service/pulse_guard.cpp $(LIB)
	$(CXX) $(CXXFLAGS) $(INC) $< $(LIB) -o $@

tests/test_solver: tests/test_solver.cpp $(LIB)
	$(CXX) $(CXXFLAGS) $(INC) $< $(LIB) -o $@

# Direct C++ library acceptance harness (the 台架程序).
bench: bench/pulse_bench
	./bench/pulse_bench

# Focused unit tests.
unit: tests/test_solver
	./tests/test_solver

# All in-process checks (unit + bench), no network service required.
test: unit bench

# Full end-to-end: build, in-process checks, start the HTTP service, run the
# Python stdlib API suite, then stop the service.
e2e:
	bash scripts/run_e2e.sh

run-service: service/pulse_service
	PORT=$(PORT) ./service/pulse_service

clean:
	rm -rf build bench/pulse_bench service/pulse_service service/pulse_guard tests/test_solver
