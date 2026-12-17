CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic

ifeq ($(strip $(QT5_DEV_ROOT)),)
QT_CFLAGS = $(shell pkg-config --cflags Qt5Widgets)
QT_LIBS = $(shell pkg-config --libs Qt5Widgets)
else
QT_ARCH = $(shell $(CXX) -print-multiarch)
QT_HEADERS = $(QT5_DEV_ROOT)/usr/include/$(QT_ARCH)/qt5
QT_CFLAGS = -I$(QT_HEADERS) -I$(QT_HEADERS)/QtWidgets -I$(QT_HEADERS)/QtGui -I$(QT_HEADERS)/QtCore
QT_LIBS = -l:libQt5Widgets.so.5 -l:libQt5Gui.so.5 -l:libQt5Core.so.5
endif

.PHONY: market-panel
market-panel: build/market_panel_demo build/feed build/feed_logger build/page_cache

build/market_panel_demo: app/market_panel.cpp app/market_panel_demo.cpp app/market_panel.h common/protocol.hpp
	mkdir -p build
ifeq ($(strip $(QT5_DEV_ROOT)),)
	@pkg-config --exists Qt5Widgets || { echo 'Qt 5 development headers are required for market-panel'; exit 1; }
endif
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -I. -fPIC -no-pie $(QT_CFLAGS) $(filter %.cpp,$^) $(LDFLAGS) $(QT_LIBS) $(LDLIBS) -o $@

build/feed: module3-feed/feed.cpp module3-feed/feed_pipeline.hpp $(wildcard common/*.hpp)
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -I. -pthread $< $(LDFLAGS) $(LDLIBS) -o $@

build/feed_logger: module3-feed/feed_logger.cpp
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LDFLAGS) $(LDLIBS) -o $@

build/page_cache: module3-feed/page_cache.cpp
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LDFLAGS) $(LDLIBS) -o $@
