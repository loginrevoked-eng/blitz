CC ?= cc
PKG_CONFIG ?= pkg-config
ROOT = ../..
TARGET = ../bin/pagedownloader.so
CPPFLAGS += -I$(ROOT) -I$(ROOT)/core/linux -I$(ROOT)/synblast/linux -I$(ROOT)/synblast/linux/picker $(shell $(PKG_CONFIG) --cflags libuv)
CFLAGS ?= -O2 -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
CFLAGS += -fPIC
ifneq ($(strip $(PAGE_HOSTNAME)),)
CPPFLAGS += -DPAGE_HOSTNAME=\"$(PAGE_HOSTNAME)\"
endif

.PHONY: all clean
all: $(TARGET)

$(TARGET): pagedownloader.c $(ROOT)/core/module/abi.h $(ROOT)/core/module/pvtable.h
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -shared -o $@ pagedownloader.c

clean:
	rm -f $(TARGET)
