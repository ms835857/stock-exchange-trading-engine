CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic

.PHONY: all clean

all: gateway

gateway: gateway.cpp ../common/fifo_util.hpp ../common/protocol.hpp
	$(CXX) $(CXXFLAGS) -I.. gateway.cpp -o gateway

clean:
	rm -f gateway
