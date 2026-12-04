CC = gcc

NPCAP_ROOT ?= C:/npcap-sdk-1.17
BUILD_DIR = build
CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS += -I. -Ipicker -I$(NPCAP_ROOT)/Include

SOURCES = $(wildcard *.c */*.c */*/*.c */*/*/*.c)
OBJECTS = $(addprefix $(BUILD_DIR)/,$(SOURCES:.c=.o))
DEPFILES = $(OBJECTS:.o=.d)

.PHONY: all clean

all: $(OBJECTS)

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(DEPFILES)

clean:
	rm -rf $(BUILD_DIR)
