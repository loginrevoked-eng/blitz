CC = gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11 -D_DEFAULT_SOURCE
BUILD_SUFFIX = $(if $(filter true,$(ADD_ASAN)),-asan,)
BUILD_DIR = build/$(PLATFORM)$(BUILD_SUFFIX)
SOURCES = assert.c ctors.c getters.c hashmap.c mutex.c panic.c parser.c str.c subcommand.c value.c
OBJECTS = $(addprefix $(BUILD_DIR)/,$(SOURCES:.c=.o))
DEPFILES = $(OBJECTS:.o=.d)

.PHONY: all clean

all: $(OBJECTS)

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

-include $(DEPFILES)

clean:
	rm -rf $(BUILD_DIR)
