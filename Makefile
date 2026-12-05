CC = gcc
PKG_CONFIG ?= pkg-config

NPCAP_ROOT ?= C:/npcap-sdk-1.17
BUILD_DIR = build
TARGET = $(BUILD_DIR)/main.exe
LUA_LIB = core/lua/lib/liblua.a
CPPFLAGS += -I. -Icore -Isynblast -Isynblast/picker -I$(NPCAP_ROOT)/Include \
	-Icore/lua/include $(shell $(PKG_CONFIG) --cflags libuv libpcre2-8)

CFLAGS ?= -O2 -Wall -Wextra -std=c11
LDFLAGS ?=
LDLIBS += -L$(NPCAP_ROOT)/Lib/x64 -lwpcap -liphlpapi -lws2_32 -lcrypto -lbcrypt \
	$(shell $(PKG_CONFIG) --libs libuv libpcre2-8)

SYNBLAST_OBJECTS = $(wildcard synblast/build/*.o synblast/build/*/*.o \
	synblast/build/*/*/*.o synblast/build/*/*/*/*.o)
CORE_OBJECTS = $(filter-out core/build/main.o,$(wildcard core/build/*.o))
CMDLINE_OBJECTS = $(wildcard cmdline/build/*.o)
ROOT_OBJECTS = $(BUILD_DIR)/main.o

.PHONY: all core synblast-objects core-objects cmdline-objects clean

all: core

core: $(ROOT_OBJECTS) synblast-objects core-objects cmdline-objects
	mkdir -p $(BUILD_DIR)
	$(CC) $(ROOT_OBJECTS) $(CORE_OBJECTS) $(SYNBLAST_OBJECTS) $(CMDLINE_OBJECTS) $(LUA_LIB) -o $(TARGET) $(LDFLAGS) $(LDLIBS)

synblast-objects:
	$(MAKE) -C synblast CC="$(CC)" CFLAGS="$(CFLAGS)" NPCAP_ROOT="$(NPCAP_ROOT)" all

core-objects:
	$(MAKE) -C core CC="$(CC)" CFLAGS="$(CFLAGS)" NPCAP_ROOT="$(NPCAP_ROOT)" PKG_CONFIG="$(PKG_CONFIG)" all

cmdline-objects:
	$(MAKE) -C cmdline CC="$(CC)" CFLAGS="$(CFLAGS) -D_DEFAULT_SOURCE" all

$(BUILD_DIR)/main.o: main.c
	mkdir -p $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(BUILD_DIR)/main.d -c $< -o $@

-include $(BUILD_DIR)/main.d

clean:
	rm -rf $(BUILD_DIR)
	$(MAKE) -C synblast clean
	$(MAKE) -C core clean
	$(MAKE) -C cmdline clean
