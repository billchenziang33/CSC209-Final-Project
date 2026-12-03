# CSC209 Socket Final Project build. Each source file is compiled separately.
CC = gcc
CPPFLAGS = -Iinclude -Isrc/client
CFLAGS = -std=gnu99 -Wall -Wextra -pedantic -O2
LDFLAGS =

BUILD = build
INTEGRATION = src/integration
CLIENT = src/client
SERVER = src/server

COMMON_OBJ = $(BUILD)/protocol.o
CLIENT_OBJ = $(BUILD)/client_main.o $(BUILD)/client.o \
	$(BUILD)/client_net.o $(BUILD)/client_cmd.o $(BUILD)/client_display.o
SERVER_OBJ = $(BUILD)/server_main.o $(BUILD)/server.o \
	$(BUILD)/server_handlers.o

.PHONY: all check clean

all: client server

client: $(CLIENT_OBJ) $(COMMON_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^

server: $(SERVER_OBJ) $(COMMON_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^

$(BUILD)/%.o: $(INTEGRATION)/%.c include/protocol.h include/client.h include/server.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/client.o: $(CLIENT)/client.c $(CLIENT)/client_internal.h include/client.h include/protocol.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/client_net.o: $(CLIENT)/client_net.c $(CLIENT)/client_internal.h include/client.h include/protocol.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/client_cmd.o: $(CLIENT)/client_cmd.c $(CLIENT)/client_internal.h include/client.h include/protocol.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/client_display.o: $(CLIENT)/client_display.c $(CLIENT)/client_internal.h include/client.h include/protocol.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/server.o: $(SERVER)/server.c $(SERVER)/server_internal.h include/server.h include/protocol.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/server_handlers.o: $(SERVER)/server_handlers.c $(SERVER)/server_internal.h include/server.h include/protocol.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

check: all $(BUILD)/test_protocol
	$(BUILD)/test_protocol
	python3 tests/client/check_client.py ./client
	python3 tests/server/check_server.py ./server
	python3 tests/integration/check_process_clients.py ./server ./client

$(BUILD)/test_protocol: tests/integration/test_protocol.c $(COMMON_OBJ) include/protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tests/integration/test_protocol.c $(COMMON_OBJ)

clean:
	rm -f client server
	rm -rf $(BUILD)
