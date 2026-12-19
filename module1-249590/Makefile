CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic

.PHONY: all clean orders-demo

all: gateway trader_client

gateway: gateway.cpp order_queue.hpp ../common/fifo_util.hpp ../common/protocol.hpp
	$(CXX) $(CXXFLAGS) -pthread -I.. gateway.cpp -o gateway

trader_client: trader_client.cpp
	$(CXX) $(CXXFLAGS) trader_client.cpp -o trader_client

orders-demo: gateway orders_panel_demo

orders_panel_demo: ../app/orders_panel.cpp ../app/orders_panel_demo.cpp ../app/orders_panel.h ../common/protocol.hpp
	@pkg-config --exists Qt5Widgets || { echo 'Install qtbase5-dev for orders-demo'; exit 1; }
	$(CXX) $(CXXFLAGS) -fPIC -no-pie $$(pkg-config --cflags Qt5Widgets) $(filter %.cpp,$^) $$(pkg-config --libs Qt5Widgets) -o $@

clean:
	rm -f gateway trader_client orders_panel_demo
