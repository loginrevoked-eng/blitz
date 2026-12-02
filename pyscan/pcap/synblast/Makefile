CC = gcc

NPCAP_ROOT ?= C:/npcap-sdk-1.17
BUILD_DIR = build
CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS += -I. -I$(NPCAP_ROOT)/Include

SOURCES = pump/ctx.c pump/rx.c pump/tx.c pump/list.c pump/str.c pump/stats.c \
	logging/logging.c route/find.c route/format.c \
	packet/cookie.c packet/endian.c packet/npcap.c packet/pkt.c packet/syn.c \
	arp/map.c arp/packet.c arp/sweep.c set/set.c throtller/rate.c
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
