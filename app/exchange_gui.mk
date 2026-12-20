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

.PHONY: exchange-gui exchange-gateway exchange-engine
exchange-gui: build/exchange_gui exchange-gateway exchange-engine

exchange-gateway:
	$(MAKE) -C module1-249590

exchange-engine:
	$(MAKE) build/engine build/settler

GUI_SOURCES := app/exchange_gui.cpp app/orders_panel.cpp app/book_panel.cpp
GUI_HEADERS := app/orders_panel.h app/book_panel.h common/protocol.hpp
ifeq ($(words $(wildcard app/market_panel.cpp module3-249579/market_panel.mk)),2)
GUI_SOURCES += app/market_panel.cpp
GUI_HEADERS += app/market_panel.h
MARKET_FLAG := -DHAS_MARKET_PANEL
include module3-249579/market_panel.mk
exchange-gui: build/feed build/feed_logger build/page_cache
endif

build/exchange_gui: $(GUI_SOURCES) $(GUI_HEADERS) app/exchange_gui.mk
ifeq ($(strip $(QT5_DEV_ROOT)),)
	@pkg-config --exists Qt5Widgets || { echo 'Install qtbase5-dev for exchange-gui'; exit 1; }
endif
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(MARKET_FLAG) -I. -fPIC -no-pie \
	  $(QT_CFLAGS) $(filter %.cpp,$^) $(LDFLAGS) \
	  $(QT_LIBS) $(LDLIBS) -o $@
