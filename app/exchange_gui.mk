CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic

.PHONY: exchange-gui exchange-gateway exchange-engine
exchange-gui: build/exchange_gui exchange-gateway exchange-engine

exchange-gateway:
	$(MAKE) -C module1-249590

exchange-engine:
	$(MAKE) build/engine build/settler

GUI_SOURCES := app/exchange_gui.cpp app/orders_panel.cpp app/book_panel.cpp
GUI_HEADERS := app/orders_panel.h app/book_panel.h common/protocol.hpp
ifeq ($(words $(wildcard app/market_panel.cpp module3-feed/market_panel.mk)),2)
GUI_SOURCES += app/market_panel.cpp
GUI_HEADERS += app/market_panel.h
MARKET_FLAG := -DHAS_MARKET_PANEL
include module3-feed/market_panel.mk
exchange-gui: build/feed build/feed_logger
endif

build/exchange_gui: $(GUI_SOURCES) $(GUI_HEADERS) app/exchange_gui.mk
	@pkg-config --exists Qt5Widgets || { echo 'Install qtbase5-dev for exchange-gui'; exit 1; }
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(MARKET_FLAG) -I. -fPIC -no-pie \
	  $$(pkg-config --cflags Qt5Widgets) $(filter %.cpp,$^) $(LDFLAGS) \
	  $$(pkg-config --libs Qt5Widgets) $(LDLIBS) -o $@
