CC      = gcc
CFLAGS  = -Wall -Wextra -O2 -D_GNU_SOURCE
LDLIBS  = -lmicrohttpd -lsqlite3 -lpthread

BUILD_DIR = build
TARGET    = panel

# main.c / web.c: HTTP + TCP servers and main()
# server.c / deser.c / proto.c / db.c / proto_handler.c / fetcher.c / mgmtpnl.c: supporting libs
SRCS = main.c web.c server.c deser.c proto.c db.c proto_handler.c fetcher.c mgmtpnl.c
OBJS = $(addprefix $(BUILD_DIR)/,$(SRCS:.c=.o))

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJS) $(LDLIBS)

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

clean:
	rm -rf $(BUILD_DIR) $(TARGET)

.PHONY: clean