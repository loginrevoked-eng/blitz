CC ?= cc
PKG_CONFIG ?= pkg-config
UNAME_S := $(shell uname -s 2>/dev/null)
ifeq ($(OS),Windows_NT)
  DETECTED_PLATFORM := win32
else ifeq ($(UNAME_S),Linux)
  DETECTED_PLATFORM := linux
else
  $(error Unsupported host platform: OS=$(OS), uname=$(UNAME_S))
endif
PLATFORM ?= $(DETECTED_PLATFORM)
BUILD_SUFFIX = $(if $(filter true,$(ADD_ASAN)),-asan,)-luajit
BUILD_DIR = build/$(PLATFORM)$(BUILD_SUFFIX)
SRC_DIR = $(PLATFORM)
CFLAGS ?= -O2 -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
CPPFLAGS += -I. -I.. -I../synblast/$(PLATFORM) -I../synblast/$(PLATFORM)/picker -I.. $(shell $(PKG_CONFIG) --cflags libuv luajit)
ifeq ($(PLATFORM),linux)
CPPFLAGS += $(shell $(PKG_CONFIG) --cflags libnftables)
EXTRA_OBJECTS = $(BUILD_DIR)/nf.o
endif
PLATFORM_SOURCES = $(wildcard $(SRC_DIR)/*.c $(SRC_DIR)/logger/*.c)
MODULE_SOURCES = $(wildcard module/*.c)
OBJECTS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(PLATFORM_SOURCES)) $(patsubst module/%.c,$(BUILD_DIR)/module/%.o,$(MODULE_SOURCES)) $(EXTRA_OBJECTS)
DEPFILES = $(OBJECTS:.o=.d)
.PHONY: all clean
all: $(OBJECTS)
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@
$(BUILD_DIR)/module/%.o: module/%.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@
$(BUILD_DIR)/nf.o: linux/nf.c linux/nf.h
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@
-include $(DEPFILES)
clean:
	rm -rf build
