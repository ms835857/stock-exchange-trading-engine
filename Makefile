CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
MODULE2 := $(wildcard module2-*)

.PHONY: all test bench
all:
ifneq ($(MODULE2),)
all: build/engine build/settler
build/engine: $(MODULE2)/engine.cpp $(wildcard $(MODULE2)/*.hpp common/*.hpp) Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -I. $< -pthread $(LDFLAGS) $(LDLIBS) -o $@

build/settler: $(MODULE2)/settler.cpp Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LDFLAGS) $(LDLIBS) -o $@

build/bench_deadlock: $(MODULE2)/bench_deadlock.cpp $(MODULE2)/resource_manager.hpp Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -I$(MODULE2) $< $(LDFLAGS) $(LDLIBS) -o $@

build/test_resource_manager: $(MODULE2)/test_resource_manager.cpp $(MODULE2)/resource_manager.hpp Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -I$(MODULE2) $< $(LDFLAGS) $(LDLIBS) -o $@

bench: build/bench_deadlock
	mkdir -p graphs
	./build/bench_deadlock graphs/bench_deadlock.csv
	python3 $(MODULE2)/plot_deadlock.py graphs/bench_deadlock.csv graphs/bench_deadlock.png

test: build/engine build/settler build/test_resource_manager
	python3 $(MODULE2)/test_engine.py ./build/engine
	./build/test_resource_manager
endif
