CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
MODULE2 := $(wildcard module2-*)

.PHONY: all test bench gui-demo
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

# QT5_DEV_ROOT can point to an extracted qtbase5-dev package when system
# development headers are unavailable. Normal installations use pkg-config.
gui-demo:
	mkdir -p build
	@if [ -n "$(QT5_DEV_ROOT)" ]; then \
	  headers="$(QT5_DEV_ROOT)/usr/include/x86_64-linux-gnu/qt5"; \
	  $(CXX) $(CPPFLAGS) $(CXXFLAGS) -fPIC -no-pie \
	    -I"$$headers" -I"$$headers/QtCore" -I"$$headers/QtGui" -I"$$headers/QtWidgets" \
	    app/book_panel.cpp app/book_panel_demo.cpp \
	    /usr/lib/x86_64-linux-gnu/libQt5Widgets.so.5 \
	    /usr/lib/x86_64-linux-gnu/libQt5Gui.so.5 \
	    /usr/lib/x86_64-linux-gnu/libQt5Core.so.5 -o build/book_panel_demo; \
	else \
	  pkg-config --exists Qt5Widgets || { echo 'Install qtbase5-dev for gui-demo'; exit 1; }; \
	  $(CXX) $(CPPFLAGS) $(CXXFLAGS) -fPIC -no-pie \
	    $$(pkg-config --cflags Qt5Widgets) app/book_panel.cpp app/book_panel_demo.cpp \
	    $$(pkg-config --libs Qt5Widgets) -o build/book_panel_demo; \
	fi
endif
