CC = gcc
AR = ar

NPCAP_ROOT ?= C:/npcap-sdk-1.17
BUILD_DIR = build
TARGET = main.exe
CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS += -I. -Iexamples -Isynblast -Isynblast/picker -I$(NPCAP_ROOT)/Include
LDLIBS += -L$(NPCAP_ROOT)/Lib/x64 -lwpcap -liphlpapi -lws2_32 -lcrypto -lbcrypt

SCANNER_SOURCES = \
	pump/ctx.c pump/rx.c pump/tx.c pump/list.c pump/str.c pump/stats.c \
	logging/logging.c route/find.c route/format.c \
	packet/cookie.c packet/endian.c packet/npcap.c packet/pkt.c packet/syn.c \
	arp/map.c arp/packet.c arp/sweep.c set/set.c throtller/rate.c packet/fnv.c
SCANNER_OBJECTS = $(addprefix synblast/build/,$(SCANNER_SOURCES:.c=.o))
MAIN_OBJECTS = $(BUILD_DIR)/main.o $(BUILD_DIR)/scanner_ext.o
PICKER_LIB = synblast/picker/build/libpicker.a

.PHONY: all clean main.exe

all: main.exe

main.exe: $(MAIN_OBJECTS)
	$(MAKE) -C synblast CC="$(CC)" CFLAGS="$(CFLAGS)" NPCAP_ROOT="$(NPCAP_ROOT)"
	$(MAKE) -C synblast/picker CC="$(CC)" AR="$(AR)" CFLAGS="$(CFLAGS)" \
		EXTRA_CPPFLAGS="-I$(abspath synblast) -I$(NPCAP_ROOT)/Include" lib
	$(CC) $(MAIN_OBJECTS) $(SCANNER_OBJECTS) $(PICKER_LIB) -o $(TARGET) $(LDLIBS)

$(BUILD_DIR)/main.o: examples/main.c examples/scanner_ext.h
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD_DIR)/scanner_ext.o: examples/scanner_ext.c examples/scanner_ext.h
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(MAIN_OBJECTS:.o=.d)

clean:
	rm -rf $(BUILD_DIR) $(TARGET)
	$(MAKE) -C synblast clean
	$(MAKE) -C synblast/picker clean
