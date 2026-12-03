# tests/client/Makefile - Build the client test driver and run the checks.
#
#   make          build build/client_driver (client module + codec + driver)
#   make check    build, then run check_client.py
#   make clean    remove build/
#
# The module-level driver uses the same codec as the project executables.
# The root Makefile's `make check` also exercises the actual ./client binary.

CC = gcc
CFLAGS = -std=gnu99 -Wall -Wextra -pedantic -g
ROOT = ../..
CPPFLAGS = -I$(ROOT)/include -I$(ROOT)/src/client
BUILD = build
CODEC_SRC ?= ../../src/integration/protocol.c

HEADERS = $(ROOT)/include/client.h $(ROOT)/include/protocol.h \
          $(ROOT)/src/client/client_internal.h
OBJS = $(BUILD)/client_driver.o $(BUILD)/codec.o \
       $(BUILD)/client.o $(BUILD)/client_net.o \
       $(BUILD)/client_cmd.o $(BUILD)/client_display.o

.PHONY: all check clean

all: $(BUILD)/client_driver

check: all
	python3 check_client.py

# Separate compilation: each source becomes its own object in build/.
$(BUILD)/client_driver: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

$(BUILD)/%.o: $(ROOT)/src/client/%.c $(HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c -o $@ $<

$(BUILD)/codec.o: $(CODEC_SRC) $(ROOT)/include/protocol.h | $(BUILD)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c -o $@ $<

$(BUILD)/client_driver.o: client_driver.c $(ROOT)/include/client.h | $(BUILD)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
