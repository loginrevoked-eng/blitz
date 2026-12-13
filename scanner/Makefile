CC ?= cc
PKG_CONFIG ?= pkg-config
ADD_ASAN ?= false
ifeq ($(ADD_ASAN),true)
  BUILD_SUFFIX := -asan
  ASAN_CFLAGS := -fsanitize=address -fno-omit-frame-pointer
  ASAN_LDFLAGS := -fsanitize=address
else ifeq ($(ADD_ASAN),false)
  BUILD_SUFFIX :=
else
  $(error ADD_ASAN must be true or false)
endif
UNAME_S := $(shell uname -s 2>/dev/null)
ifeq ($(OS),Windows_NT)
  DETECTED_PLATFORM := win32
else ifeq ($(UNAME_S),Linux)
  DETECTED_PLATFORM := linux
else
  $(error Unsupported host platform: OS=$(OS), uname=$(UNAME_S))
endif
PLATFORM ?= $(DETECTED_PLATFORM)
LUAJIT_SUFFIX = -luajit
BUILD_DIR = build/$(PLATFORM)$(BUILD_SUFFIX)$(LUAJIT_SUFFIX)
TARGET = $(BUILD_DIR)/main$(if $(filter win32,$(PLATFORM)),.exe,)
CFLAGS ?= -O2 -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
override CFLAGS += $(ASAN_CFLAGS)
CPPFLAGS += -I. -Icore/$(PLATFORM) -Isynblast/$(PLATFORM) -Isynblast/$(PLATFORM)/picker $(shell $(PKG_CONFIG) --cflags libuv inih luajit)
LDFLAGS += -lssl -lcrypto -lpcap
override LDFLAGS += $(ASAN_LDFLAGS)
LDLIBS += $(shell $(PKG_CONFIG) --libs libuv inih luajit) -pthread -lm
ifeq ($(PLATFORM),win32)
NPCAP_ROOT ?= C:/npcap-sdk-1.17
CPPFLAGS += -I$(NPCAP_ROOT)/Include
LDLIBS += -L$(NPCAP_ROOT)/Lib/x64 -lwpcap -liphlpapi -lws2_32 -lssl -lcrypto -lbcrypt
else
CPPFLAGS += $(shell $(PKG_CONFIG) --cflags libpcap openssl libnftables)
LDLIBS += $(shell $(PKG_CONFIG) --libs libpcap openssl libnftables) -ldl
endif

SYNBLAST_OBJECTS = $(wildcard synblast/build/$(PLATFORM)$(BUILD_SUFFIX)/*.o synblast/build/$(PLATFORM)$(BUILD_SUFFIX)/*/*.o synblast/build/$(PLATFORM)$(BUILD_SUFFIX)/*/*/*.o synblast/build/$(PLATFORM)$(BUILD_SUFFIX)/*/*/*/*.o)
CORE_OBJECTS = $(filter-out core/build/$(PLATFORM)$(BUILD_SUFFIX)$(LUAJIT_SUFFIX)/main.o,$(wildcard core/build/$(PLATFORM)$(BUILD_SUFFIX)$(LUAJIT_SUFFIX)/*.o core/build/$(PLATFORM)$(BUILD_SUFFIX)$(LUAJIT_SUFFIX)/logger/*.o core/build/$(PLATFORM)$(BUILD_SUFFIX)$(LUAJIT_SUFFIX)/module/*.o))
CMDLINE_OBJECTS = $(wildcard cmdline/build/$(PLATFORM)$(BUILD_SUFFIX)/*.o)
ROOT_OBJECTS = $(BUILD_DIR)/main.o

.PHONY: all core synblast-objects core-objects cmdline-objects plugins clean
all: core
core: $(ROOT_OBJECTS) synblast-objects core-objects cmdline-objects plugins
	mkdir -p $(BUILD_DIR)
	$(CC) $(ROOT_OBJECTS) $(CORE_OBJECTS) $(SYNBLAST_OBJECTS) $(CMDLINE_OBJECTS) -o $(TARGET) $(LDFLAGS) $(LDLIBS)
synblast-objects:
	$(MAKE) -C synblast CC="$(CC)" CFLAGS="$(CFLAGS)" PLATFORM="$(PLATFORM)" ADD_ASAN="$(ADD_ASAN)" NPCAP_ROOT="$(NPCAP_ROOT)" all
core-objects:
	$(MAKE) -C core CC="$(CC)" CFLAGS="$(CFLAGS) -D_DEFAULT_SOURCE" PLATFORM="$(PLATFORM)" ADD_ASAN="$(ADD_ASAN)" PKG_CONFIG="$(PKG_CONFIG)" all
cmdline-objects:
	$(MAKE) -C cmdline CC="$(CC)" CFLAGS="$(CFLAGS) -D_DEFAULT_SOURCE" PLATFORM="$(PLATFORM)" ADD_ASAN="$(ADD_ASAN)" all
plugins:
	$(MAKE) -C plugins CC="$(CC)" PKG_CONFIG="$(PKG_CONFIG)" PAGE_HOSTNAME="$(PAGE_HOSTNAME)" all
$(ROOT_OBJECTS): main.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(BUILD_DIR)/main.d -c $< -o $@
-include $(BUILD_DIR)/main.d
clean:
	rm -rf build
	$(MAKE) -C synblast clean
	$(MAKE) -C core clean
	$(MAKE) -C cmdline clean
	$(MAKE) -C plugins clean
