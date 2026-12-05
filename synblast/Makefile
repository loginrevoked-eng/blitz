CC = gcc

NPCAP_ROOT ?= C:/npcap-sdk-1.17
BUILD_DIR = build
CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS += -I. -Ipicker -I$(NPCAP_ROOT)/Include

SOURCES = $(filter-out example.c,$(wildcard *.c */*.c */*/*.c */*/*/*.c))
OBJECTS = $(addprefix $(BUILD_DIR)/,$(SOURCES:.c=.o))
DEPFILES = $(OBJECTS:.o=.d)
EXAMPLE = $(BUILD_DIR)/example.exe
EXAMPLE_LDLIBS ?= -L$(NPCAP_ROOT)/Lib/x64 -lwpcap -liphlpapi -lws2_32 -lcrypto -lbcrypt

.PHONY: all clean example

all: $(OBJECTS)

example: $(EXAMPLE)

$(EXAMPLE): $(OBJECTS) example.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $^ -o $@ $(LDFLAGS) $(EXAMPLE_LDLIBS)

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(DEPFILES)

clean:
	rm -rf $(BUILD_DIR)
