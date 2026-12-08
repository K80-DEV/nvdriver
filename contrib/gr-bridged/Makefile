# SPDX-License-Identifier: MIT
# gr-bridged: resident GR compute bridge for nvidia_rs.ko (contrib, userspace only).
CC ?= cc
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -Wshadow -Wformat=2
BUILD ?= build
LIB_SRCS := lib/gr_taxonomy.c
TESTS := test_taxonomy

.PHONY: all test clean
all: $(BUILD)/libgrd.a

$(BUILD)/%.o: lib/%.c lib/*.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<
$(BUILD)/libgrd.a: $(LIB_SRCS:lib/%.c=$(BUILD)/%.o)
	$(AR) rcs $@ $^
$(BUILD)/test_%: tests/test_%.c $(BUILD)/libgrd.a tests/gr_test.h
	$(CC) $(CFLAGS) -o $@ $< $(BUILD)/libgrd.a $(TEST_LDLIBS)
test: $(TESTS:%=$(BUILD)/%)
	@set -e; for t in $(TESTS); do $(BUILD)/$$t; done
$(BUILD):
	mkdir -p $@
clean:
	rm -rf $(BUILD)
