# SPDX-License-Identifier: MIT
# gr-bridged: resident GR compute bridge for nvidia_rs.ko (contrib, userspace only).
CC ?= cc
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -Wshadow -Wformat=2
BUILD ?= build
LIB_SRCS := lib/gr_taxonomy.c lib/gr_proto.c lib/gr_tickets.c lib/gr_hw.c lib/gr_sim.c \
            lib/gr_engine.c lib/gr_server.c lib/gr_client.c lib/gr_daemon.c lib/gr_budget.c
TESTS := test_taxonomy test_proto test_engine test_server test_batch test_poll test_soak test_workers
BINS := $(BUILD)/grd-sim $(BUILD)/grctl $(BUILD)/grclassify $(BUILD)/grbudget
TEST_LDLIBS := -lpthread

# The spine is the certified probe74 source, verbatim (checked by sha256), plus gr_park.patch.
# It is compiled with the probe's own lenient flags; only our code gets -Werror.
SPINE_CFLAGS ?= -O2 -g -std=gnu11 -Wno-unused-result

.PHONY: all test clean spine
all: $(BUILD)/libgrd.a $(BINS)

$(BUILD)/%.o: lib/%.c lib/*.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<
$(BUILD)/libgrd.a: $(LIB_SRCS:lib/%.c=$(BUILD)/%.o)
	$(AR) rcs $@ $^
$(BUILD)/test_%: tests/test_%.c $(BUILD)/libgrd.a tests/gr_test.h
	$(CC) $(CFLAGS) -o $@ $< $(BUILD)/libgrd.a $(TEST_LDLIBS)
$(BUILD)/grd-sim: daemon/grd_sim.c $(BUILD)/libgrd.a
	$(CC) $(CFLAGS) -o $@ $< $(BUILD)/libgrd.a
$(BUILD)/grclassify: tools/grclassify.c $(BUILD)/libgrd.a
	$(CC) $(CFLAGS) -o $@ $< $(BUILD)/libgrd.a
$(BUILD)/grbudget: tools/grbudget.c $(BUILD)/libgrd.a
	$(CC) $(CFLAGS) -o $@ $< $(BUILD)/libgrd.a
$(BUILD)/grctl: tools/grctl.c $(BUILD)/libgrd.a
	$(CC) $(CFLAGS) -o $@ $< $(BUILD)/libgrd.a
test: $(TESTS:%=$(BUILD)/%) $(BINS) spine
	@set -e; for t in $(TESTS); do $(BUILD)/$$t; done
	sh tests/soak_cli.sh $(BUILD)
	sh tests/soak_drift.sh $(BUILD)
	sh tests/test_dstate.sh
	sh tests/restart_sim.sh $(BUILD)
$(BUILD)/spine/rmapi_probe74_park.c: spine/rmapi_probe74.c spine/rmapi_probe74.c.sha256 spine/gr_park.patch | $(BUILD)
	cd spine && sha256sum -c --quiet rmapi_probe74.c.sha256
	mkdir -p $(BUILD)/spine
	cp spine/rmapi_probe74.c $(BUILD)/spine/rmapi_probe74.c
	cd $(BUILD)/spine && patch -s -p1 < $(CURDIR)/spine/gr_park.patch && mv rmapi_probe74.c rmapi_probe74_park.c
$(BUILD)/spine/gr_spine.o: spine/gr_spine.c spine/gr_spine.h lib/*.h | $(BUILD)
	mkdir -p $(BUILD)/spine
	$(CC) $(CFLAGS) -c -o $@ $<
# gr-spine: the hardware daemon. Built and linked here; run only on the rig (UNTESTED as parked).
$(BUILD)/gr-spine: $(BUILD)/spine/rmapi_probe74_park.c $(BUILD)/spine/gr_spine.o $(BUILD)/libgrd.a
	$(CC) $(SPINE_CFLAGS) -DGR_PARK_SPINE -Ispine -o $@ $< $(BUILD)/spine/gr_spine.o $(BUILD)/libgrd.a
# The unpatched probe must still build: the hook is inert without GR_PARK_SPINE.
$(BUILD)/probe74-stock: spine/rmapi_probe74.c | $(BUILD)
	$(CC) $(SPINE_CFLAGS) -o $@ $<
spine: $(BUILD)/gr-spine $(BUILD)/probe74-stock
$(BUILD):
	mkdir -p $@
clean:
	rm -rf $(BUILD)
