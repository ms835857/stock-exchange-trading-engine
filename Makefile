CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
MODULE2 := $(wildcard module2-*)

.PHONY: all test
all:
ifneq ($(MODULE2),)
all: build/engine
build/engine: $(MODULE2)/engine.cpp $(wildcard $(MODULE2)/*.hpp common/*.hpp) Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -I. $< -pthread $(LDFLAGS) $(LDLIBS) -o $@

test: build/engine
	python3 $(MODULE2)/test_engine.py ./build/engine
endif
