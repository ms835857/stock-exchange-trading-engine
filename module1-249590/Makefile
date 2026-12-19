CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic

.PHONY: all clean

all: gateway trader_client

gateway: gateway.cpp order_queue.hpp ../common/fifo_util.hpp ../common/protocol.hpp
	$(CXX) $(CXXFLAGS) -pthread -I.. gateway.cpp -o gateway

trader_client: trader_client.cpp
	$(CXX) $(CXXFLAGS) trader_client.cpp -o trader_client

clean:
	rm -f gateway trader_client
