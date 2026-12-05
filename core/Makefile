CC = gcc
PKG_CONFIG ?= pkg-config

NPCAP_ROOT ?= C:/npcap-sdk-1.17
BUILD_DIR = build
CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS += -I.. -I../synblast -I../synblast/picker -I$(NPCAP_ROOT)/Include \
	-Ilua/include $(shell $(PKG_CONFIG) --cflags libuv libpcre2-8)

SOURCES = $(wildcard *.c logger/*.c)
OBJECTS = $(addprefix $(BUILD_DIR)/,$(notdir $(SOURCES:.c=.o)))
DEPFILES = $(OBJECTS:.o=.d)

.PHONY: all clean

all: $(OBJECTS)

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

$(BUILD_DIR)/logger.o: logger/logger.c
	mkdir -p $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

$(BUILD_DIR)/luapi.o: logger/luapi.c
	mkdir -p $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

-include $(DEPFILES)

clean:
	rm -rf $(BUILD_DIR)
