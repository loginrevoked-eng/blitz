CC ?= cc
UNAME_S := $(shell uname -s 2>/dev/null)
ifeq ($(OS),Windows_NT)
  DETECTED_PLATFORM := win32
else ifeq ($(UNAME_S),Linux)
  DETECTED_PLATFORM := linux
else
  $(error Unsupported host platform: OS=$(OS), uname=$(UNAME_S))
endif
PLATFORM ?= $(DETECTED_PLATFORM)
BUILD_SUFFIX = $(if $(filter true,$(ADD_ASAN)),-asan,)
BUILD_DIR = build/$(PLATFORM)$(BUILD_SUFFIX)
SRC_DIR = $(PLATFORM)
CFLAGS ?= -O2 -Wall -Wextra -std=c11 -D_DEFAULT_SOURCE
CPPFLAGS += -I$(SRC_DIR) -I$(SRC_DIR)/picker

SOURCES = $(filter-out $(SRC_DIR)/example.c,$(wildcard $(SRC_DIR)/*.c $(SRC_DIR)/*/*.c $(SRC_DIR)/*/*/*.c $(SRC_DIR)/*/*/*/*.c))
OBJECTS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SOURCES))
DEPFILES = $(OBJECTS:.o=.d)

ifeq ($(PLATFORM),win32)
NPCAP_ROOT ?= C:/npcap-sdk-1.17
CPPFLAGS += -I$(NPCAP_ROOT)/Include
LDLIBS += -L$(NPCAP_ROOT)/Lib/x64 -lwpcap -liphlpapi -lws2_32 -lcrypto -lbcrypt
else
CPPFLAGS += $(shell pkg-config --cflags libpcap openssl)
LDLIBS += $(shell pkg-config --libs libpcap openssl) -pthread
endif

.PHONY: all clean example
all: $(OBJECTS)
example: $(BUILD_DIR)/example
$(BUILD_DIR)/example: $(OBJECTS) $(SRC_DIR)/example.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $^ -o $@ $(LDFLAGS) $(LDLIBS)
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@
-include $(DEPFILES)
clean:
	rm -rf build
