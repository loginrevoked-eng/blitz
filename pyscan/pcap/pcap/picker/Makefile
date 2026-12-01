CC = gcc
AR = ar

CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS += -I. -I.. -Iaddr -Ibucket -Icrypto -Ijson -Ipool $(EXTRA_CPPFLAGS)

BUILD_DIR = build
LIBRARY = $(BUILD_DIR)/libpicker.a

PICKER_SOURCES = \
	addr/cidr.c \
	addr/exclusion.c \
	bucket/bucket.c \
	bucket/deser.c \
	pool/init.c \
	pool/picker.c \
	pool/portlist.c \
	pool/resume.c \
	pool/time.c \
	crypto/feistel.c \
	crypto/random.c \
	json/crud.c \
	json/json.c \
	json/map.c \
	json/repr.c \
	json/value.c

PICKER_OBJECTS = $(addprefix $(BUILD_DIR)/,$(PICKER_SOURCES:.c=.o))
OBJECTS = $(PICKER_OBJECTS)
DEPFILES = $(OBJECTS:.o=.d)

.PHONY: all lib clean

all: $(OBJECTS)

lib: $(LIBRARY)

$(LIBRARY): $(OBJECTS)
	$(AR) rcs $@ $^

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(DEPFILES)

clean:
	rm -rf $(BUILD_DIR)
