# SPDX-License-Identifier: MIT
# gr-bridged: resident GR compute bridge for nvidia_rs.ko (contrib, userspace only).
CC ?= cc
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -Wshadow -Wformat=2
BUILD ?= build
LIB_SRCS := lib/gr_taxonomy.c lib/gr_proto.c lib/gr_tickets.c lib/gr_hw.c lib/gr_sim.c \
            lib/gr_engine.c lib/gr_server.c lib/gr_client.c lib/gr_daemon.c lib/gr_budget.c lib/gr_notify.c
TESTS := test_taxonomy test_proto test_engine test_server test_batch test_poll test_soak test_workers test_notify
BINS := $(BUILD)/grd-sim $(BUILD)/grctl $(BUILD)/grclassify $(BUILD)/grbudget
TEST_LDLIBS := -lpthread

# The spine is the certified probe74 source, verbatim (checked by sha256), plus gr_park.patch.
# It is compiled with the probe's own lenient flags; only our code gets -Werror.
SPINE_CFLAGS ?= -O2 -g -std=gnu11 -Wno-unused-result

# Deploy map (ledger s89: everything persistent under /opt, never tmpfs).
DESTDIR ?=
PREFIX ?= /opt/gr-bridged
UNITDIR ?= /etc/systemd/system
DEFAULTSDIR ?= /etc/default
# Optional extras: the compiled kernel code the spine loads, and the dualcard-switch script.
CODE_BIN ?=
SWITCH ?=
INSTALL ?= install
MANIFEST = $(DESTDIR)$(PREFIX)/MANIFEST.sha256
INST_BINS = gr-spine grd-sim grctl grclassify grbudget
INST_TOOLS = tools/soak.sh tools/accept_batch.sh tools/poll_bench.sh tools/dstate_check.sh tools/restart_cycle.sh
INST_DOCS = docs/PROTOCOL.md docs/SPINE.md docs/BATCHING.md docs/POLL.md docs/SOAK.md docs/WORKERS.md \
            docs/M6-WEDGE.md docs/PACKAGING.md docs/SCALING.md

.PHONY: all test clean spine install uninstall verify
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
	python3 tests/test_notify_daemon.py $(BUILD)
	sh tests/test_install.sh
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

# install: binaries, tools, docs, unit; /etc/default only if absent (it is configuration).
# A sha256 manifest of everything installed under PREFIX makes `verify` and `uninstall` exact.
install: all spine
	$(INSTALL) -d -m 0755 $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/tools $(DESTDIR)$(PREFIX)/docs \
		$(DESTDIR)$(PREFIX)/spine $(DESTDIR)$(UNITDIR) $(DESTDIR)$(DEFAULTSDIR)
	for b in $(INST_BINS); do $(INSTALL) -m 0755 $(BUILD)/$$b $(DESTDIR)$(PREFIX)/bin/$$b || exit 1; done
	for t in $(INST_TOOLS); do $(INSTALL) -m 0755 $$t $(DESTDIR)$(PREFIX)/tools/ || exit 1; done
	for d in $(INST_DOCS); do $(INSTALL) -m 0644 $$d $(DESTDIR)$(PREFIX)/docs/ || exit 1; done
	$(INSTALL) -m 0644 spine/rmapi_probe74.c spine/rmapi_probe74.c.sha256 spine/gr_park.patch $(DESTDIR)$(PREFIX)/spine/
	if [ -n "$(CODE_BIN)" ]; then $(INSTALL) -m 0644 $(CODE_BIN) $(DESTDIR)$(PREFIX)/spine/native_hello_sm70.bin; fi
	if [ -n "$(SWITCH)" ]; then $(INSTALL) -m 0755 $(SWITCH) $(DESTDIR)$(PREFIX)/bin/dualcard-switch; fi
	$(INSTALL) -m 0644 systemd/gr-bridged.service $(DESTDIR)$(UNITDIR)/gr-bridged.service
	[ -e $(DESTDIR)$(DEFAULTSDIR)/gr-bridged ] || $(INSTALL) -m 0644 systemd/gr-bridged.default $(DESTDIR)$(DEFAULTSDIR)/gr-bridged
	cd $(DESTDIR)$(PREFIX) && find . -type f ! -name MANIFEST.sha256 | LC_ALL=C sort | xargs sha256sum > MANIFEST.sha256
	cd $(DESTDIR)$(UNITDIR) && sha256sum gr-bridged.service | sed 's|  |  @UNITDIR@/|' >> $(MANIFEST)
	@echo "installed to $(DESTDIR)$(PREFIX); run 'systemctl daemon-reload' (not done here)"

# verify: every file in the manifest present and unmodified, binaries runnable, unit sane.
verify:
	@test -f $(MANIFEST) || { echo "verify: no manifest at $(MANIFEST)"; exit 1; }
	cd $(DESTDIR)$(PREFIX) && sed 's|@UNITDIR@|$(DESTDIR)$(UNITDIR)|' MANIFEST.sha256 | sha256sum -c --quiet
	cd $(DESTDIR)$(PREFIX)/spine && sha256sum -c --quiet rmapi_probe74.c.sha256
	$(DESTDIR)$(PREFIX)/bin/grctl -h > /dev/null
	$(DESTDIR)$(PREFIX)/bin/grbudget > /dev/null || true
	@grep -q '^ExecStart=$(PREFIX)/bin/gr-spine' $(DESTDIR)$(UNITDIR)/gr-bridged.service
	@if command -v systemd-analyze > /dev/null && [ -z "$(DESTDIR)" ]; then systemd-analyze verify $(UNITDIR)/gr-bridged.service; fi
	@test -f $(DESTDIR)$(PREFIX)/spine/native_hello_sm70.bin || echo "verify: WARNING no spine code binary (install with CODE_BIN=...)"
	@echo "verify: OK ($(DESTDIR)$(PREFIX))"

# uninstall: removes exactly what the manifest lists, then empty dirs; keeps /etc/default.
uninstall:
	@test -f $(MANIFEST) || { echo "uninstall: no manifest at $(MANIFEST)"; exit 1; }
	cd $(DESTDIR)$(PREFIX) && sed 's|@UNITDIR@|$(DESTDIR)$(UNITDIR)|' MANIFEST.sha256 | awk '{print $$2}' | while read f; do rm -f "$$f"; done
	rm -f $(MANIFEST)
	for d in bin tools docs spine; do rmdir $(DESTDIR)$(PREFIX)/$$d 2> /dev/null || true; done
	rmdir $(DESTDIR)$(PREFIX) 2> /dev/null || true
	@echo "uninstalled from $(DESTDIR)$(PREFIX) (kept $(DESTDIR)$(DEFAULTSDIR)/gr-bridged)"
clean:
	rm -rf $(BUILD)
