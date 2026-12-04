CC = gcc
PKG_CONFIG ?= pkg-config

NPCAP_ROOT ?= C:/npcap-sdk-1.17
BUILD_DIR = build
TARGET = $(BUILD_DIR)/main.exe

CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS += -I. -Isynblast -Isynblast/picker -I$(NPCAP_ROOT)/Include \
	$(shell $(PKG_CONFIG) --cflags libuv libpcre2-8)
LDLIBS += -L$(NPCAP_ROOT)/Lib/x64 -lwpcap -liphlpapi -lws2_32 -lcrypto -lbcrypt \
	$(shell $(PKG_CONFIG) --libs libuv libpcre2-8)

ROOT_OBJECTS = $(BUILD_DIR)/main.o $(BUILD_DIR)/telnet.o $(BUILD_DIR)/pairs.o
SYNBLAST_OBJECTS = $(wildcard synblast/build/*.o synblast/build/*/*.o synblast/build/*/*/*.o)
DEPFILES = $(ROOT_OBJECTS:.o=.d)

.PHONY: all clean synblast-objects

all: $(TARGET)

$(TARGET): $(ROOT_OBJECTS) synblast-objects
	$(CC) $(ROOT_OBJECTS) $(SYNBLAST_OBJECTS) -o $@ $(LDFLAGS) $(LDLIBS)

synblast-objects:
	$(MAKE) -C synblast CC="$(CC)" CFLAGS="$(CFLAGS)" NPCAP_ROOT="$(NPCAP_ROOT)" all

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

-include $(DEPFILES)

clean:
	rm -rf $(BUILD_DIR)
	$(MAKE) -C synblast clean
