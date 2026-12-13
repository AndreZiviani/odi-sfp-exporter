# odi-sfp-exporter — Prometheus exporter for RTL9601-based GPON SFP ONU sticks.
#
# Host targets shell out to the toolchain container; the C build re-enters
# this Makefile there with IN_CONTAINER=1.
#
# The container is the freestanding toolchain image from odi-toolchain,
# pinned by digest in toolchain.env and pulled on first use;
# TOOLCHAIN_IMAGE overrides it (scripts/toolchain-image.sh, docs/BUILDING.md).
include toolchain.env
TOOLCHAIN_IMAGE ?= $(TOOLCHAIN_IMAGE_PINNED)
IMAGE   := $(TOOLCHAIN_IMAGE)
BUILD   := build

# Stick connection, for `make deploy`. IP is deliberately unset so
# a bare `make deploy` only prints the recipe instead of talking to the network.
# The stick cannot open connections to us, so it listens and this host
# connects.
IP        ?=
PORT      ?= 12345

# Which binary the one-off targets act on.
BIN  ?= $(BUILD)/metricsd

# Baked into the binary and exported as gpon_exporter_build_info. It exists
# because the exporter can be replaced WITHOUT reflashing: a copy started by
# hand, or one a boot script prefers from the config partition (the jffs2
# partition a reflash does not touch), can outlive the image it was built
# against with nothing in the metrics to say so. Computed on the host: the
# toolchain container has no git and no repo history.
BUILD_ID ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo unknown)

ifeq ($(IN_CONTAINER),1)

# ---------------------------------------------------------------- in container

CROSS   := mips-linux-gnu-
CC      := $(CROSS)gcc
STRIP   := $(CROSS)strip

# -march=mips1     RLX5281 is MIPS-I class
# -EB              big-endian, per CONFIG_CPU_BIG_ENDIAN in Realtek's 9601b config
# -msoft-float     RLX cores have no FPU
# -G0              no gp-relative small data — _start never sets up $gp
# -fno-pic
# -mno-abicalls    plain static ELF, no GOT
# -ffreestanding   no libc, and no turning our loops back into libc calls
CFLAGS  := -std=c99 -Os -Wall -Wextra \
           -march=mips1 -mabi=32 -EB -msoft-float -G0 \
           -fno-pic -mno-abicalls -ffreestanding -fno-builtin

# The hardening odi-oss builds its own tools with (src/harden.mk there):
# -fstack-protector-strong       a guard word below the saved registers of
#                                every function with a local array or a local
#                                whose address is taken, checked on return.
#                                The guard and the failure path are ours, in
#                                src/start.S: no libc provides them.
# -fstack-clash-protection       probes every page of a frame larger than one
#                                page, so no frame can step over the guard gap
#                                below the stack.
# -ftrivial-auto-var-init=zero   locals start at zero, never at what the last
#                                call left on the stack.
# -fno-strict-overflow           signed and pointer overflow wrap, so a bounds
#                                check written as an overflow test is never
#                                optimised away.
# -Wvla                          a variable-length array is an attacker-sized
#                                stack allocation; there are none, keep it so.
# -z noexecstack                 PT_GNU_STACK without the execute bit.
# scripts/check-hardening.sh checks the result before the strip. A binary
# that fails it is deleted (.DELETE_ON_ERROR below), so the next make links
# and checks it again instead of taking the unchecked file as up to date.
CFLAGS  += -fstack-protector-strong -fstack-clash-protection \
           -ftrivial-auto-var-init=zero -fno-strict-overflow -Wvla \
           -fno-tree-loop-distribute-patterns

# Passed in from the host target; the header defaults it if absent so a bare
# in-container build still compiles.
BUILD_ID ?=
ifneq ($(BUILD_ID),)
CFLAGS  += -DBUILD_ID='"$(BUILD_ID)"'
endif

LDFLAGS := -nostdlib -nostartfiles -static -Wl,-e,_start -Wl,--build-id=none \
           -Wl,-z,noexecstack

HDRS := $(wildcard src/*.h)

# BUILD_ID is compiled in, but it is a make VARIABLE -- make cannot see it
# change, so with the sources untouched it will not rebuild and the binary keeps
# whatever stamp it was last compiled with.
#
# That shipped: an image was built whose manifest said exporter
# v1.0.1-7-gb4d4e9f while /bin/metricsd inside it reported
# v1.0.1-6-g60083e9-dirty. The code was current; only the stamp was stale, and
# the manifest -- whose entire job is saying what is on the stick -- was wrong.
# gpon_exporter_build_info caught it on the first boot after flashing, which is
# exactly why that metric exists.
#
# Park the value in a file and depend on the file. FORCE makes the recipe run
# every time; `cmp` means the file is only rewritten, and the mtime only moves,
# when the value actually differs.
.DELETE_ON_ERROR:
.PHONY: FORCE
$(BUILD)/.build-id: FORCE | $(BUILD)
	@printf '%s' '$(BUILD_ID)' | cmp -s - $@ 2>/dev/null || printf '%s' '$(BUILD_ID)' > $@

# src itself as well: a header deleted from it is no longer in HDRS, and
# without the directory's mtime nothing would be newer than the binary, so
# the include that still names it would not fail until the next clean build.
$(BUILD)/metricsd: src/start.S src/metricsd.c $(HDRS) src $(BUILD)/.build-id scripts/check-hardening.sh Makefile | $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.S %.c,$^)
	sh scripts/check-hardening.sh $(CROSS) $@
	$(STRIP) $@

# The same program with mono_ms() answering that the kernel has no clock,
# for the deadlines that are then a budget of waits (make omcicli-test).
# Never shipped.
$(BUILD)/metricsd-noclock: src/start.S src/metricsd.c $(HDRS) src $(BUILD)/.build-id scripts/check-hardening.sh Makefile | $(BUILD)
	$(CC) $(CFLAGS) -DMETRICSD_TEST_NO_CLOCK $(LDFLAGS) -o $@ $(filter %.S %.c,$^)
	sh scripts/check-hardening.sh $(CROSS) $@
	$(STRIP) $@

# reap_abandoned() against children that did and did not exit
# (test/test_reap.c, make reap-test). Never shipped.
$(BUILD)/test_reap: src/start.S test/test_reap.c $(HDRS) src | $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.S %.c,$^)

$(BUILD):
	mkdir -p $@

else

# --------------------------------------------------------------------- on host

RUN   := docker run --rm -v "$(CURDIR)":/src -w /src $(IMAGE)

.PHONY: all httpd image verify isa test silent-client-test omcicli-test reap-test rules run deploy shell clean release sums

# What you almost always want: the exporter, checked.
all: httpd verify isa test

image:
	@TOOLCHAIN_IMAGE='$(IMAGE)' scripts/toolchain-image.sh >/dev/null

## --- targets -----------------------------------------------------------------

# The Prometheus exporter, standalone HTTP server. This is the one that works
# on the ODI stick — Realtek's boa has no external-CGI path.
httpd: image
	$(RUN) make IN_CONTAINER=1 BUILD_ID='$(BUILD_ID)' $(BUILD)/metricsd

## --- inspection --------------------------------------------------------------

# The pure headers -- src/wrap.h (the octet-counter wraparound logic),
# src/resetinfo.h (the /proc/odi_ramlog_prev parse), src/confighash.h (the
# md5sum parse and stat comparison behind gpon_config_info), src/slot_state.h,
# src/host_link.h, src/respawn_state.h, src/cpu_stat.h, src/soc_temp.h,
# src/meminfo.h, src/provision.h, src/gpon_link.h, src/gpon_flow.h,
# src/transceiver.h, src/image_info.h, src/olt_info.h and src/srvflow.h -- and
# the mib_* tables in src/metrics_body.h have no MIPS-specific code, so they
# are tested with the HOST compiler -- no Docker, no qemu-user. The
# test_*.c files are real unit tests; test_metrics.sh is a fixture check on
# the mib_* tables themselves, since there is no host binary to point a fake
# diag output at.
# A temp file, not $(BUILD)/test_wrap: on CI $(BUILD) is created by `make
# httpd`'s container as root (see the `sums` comment below), so a host-side
# write into it fails with EACCES on Linux runners -- the same trap that bit
# `sums` once already.
test:
	@for u in test_wrap test_resetinfo test_confighash test_slot_state test_host_link test_respawn_state test_provision test_gpon_link test_gpon_flow test_transceiver test_soc_temp test_cpu_stat test_image_info test_olt_info test_srvflow test_meminfo; do \
		t=$$(mktemp); \
		$(CC) -std=c99 -Wall -Wextra -o "$$t" test/$$u.c; rc=$$?; \
		if [ $$rc -eq 0 ]; then "$$t"; rc=$$?; fi; \
		rm -f "$$t"; \
		[ $$rc -eq 0 ] || exit $$rc; \
	done
	sh test/test_metrics.sh

# The alerting rules: `promtool check rules` on prometheus/alerts.yml, then
# its unit tests, prometheus/alerts_test.yml. Host-side like `test`, but in
# the upstream Prometheus image rather than the toolchain one, pinned by
# digest for the same reason the toolchain is: a newer promtool may parse or
# evaluate differently, and that should be a visible change here.
PROMETHEUS_IMAGE ?= prom/prometheus:v3.15.0@sha256:efd719c99d83b060d9daefdcf00360461adf279f45ef5391f8d111892118753e
PROMTOOL := docker run --rm -v "$(CURDIR)/prometheus":/w -w /w --entrypoint promtool $(PROMETHEUS_IMAGE)
rules:
	$(PROMTOOL) check rules alerts.yml
	$(PROMTOOL) test rules alerts_test.yml

verify: image
	$(RUN) scripts/verify.sh $(BIN)

# The ISA gate, shared with the other RLX5281 projects and installed in the
# toolchain image: isa-audit refuses an instruction known to trap (or any
# floating point); isa-allowlist reports any mnemonic never executed on the
# hardware. A trap fails the target. An unverified mnemonic (isa-allowlist
# exit 2) is printed as UNVERIFIED and does not, since the fix is to execute
# it on a device and extend the list in odi-toolchain -- CI turns that line
# into a warning.
isa: image
	$(RUN) isa-audit $(BIN)
	@$(RUN) isa-allowlist $(BIN); rc=$$?; [ $$rc = 0 ] || [ $$rc = 2 ]

# Run a built binary under qemu-user. Proves logic and syscalls; does NOT prove
# instruction legality — qemu emulates full MIPS32 and will happily execute the
# `mul` and `clz` that trap on real hardware. Use `make isa` for that.
run: image
	@$(RUN) qemu-mips-static $(BIN) $(ARGS)

# The accept loop under qemu-user: a client that connects and sends nothing
# is dropped after its 5 s request wait and the scrape behind it is answered,
# and a request longer than one read must still end in a clean close
# (test/test_silent_client.py).
silent-client-test: httpd
	$(RUN) python3 test/test_silent_client.py $(BIN)

# What a scrape reports for each way omcicli can answer, under qemu-user
# with a stand-in /bin/omcicli inside the container (test/test_omcicli.py):
# the vendor dump with its one service in row 200, odi-oss omcid, omcicli's
# own error, nothing at all, a child that does not finish in 2 s, one that
# closes its output and sleeps, one that says the dump may be incomplete and
# one that keeps writing, and the answer again with SIGCHLD ignored by the
# launcher; then an answer with pauses in it, a silent child and the one that
# keeps writing again, from a build without a clock.
omcicli-test: httpd
	$(RUN) make IN_CONTAINER=1 BUILD_ID='$(BUILD_ID)' $(BUILD)/metricsd-noclock
	$(RUN) python3 test/test_omcicli.py $(BIN) $(BUILD)/metricsd-noclock

# The sweep for the children kill_and_reap() gave up on (test/test_reap.c).
reap-test:
	$(RUN) make IN_CONTAINER=1 BUILD_ID='$(BUILD_ID)' $(BUILD)/test_reap
	$(RUN) qemu-mips-static $(BUILD)/test_reap

## --- moving files ------------------------------------------------------------

# make deploy BIN=build/metricsd IP=192.168.1.1
deploy:
	@scripts/deploy.sh $(BIN) $(if $(IP),$(IP) $(PORT))

# The build and the gates the release workflow runs after it (the workflow also
# runs `make test` and `make rules`), so a tag cannot fail on them for something
# you could have caught locally.
#
# It runs the SAME targets rather than repeating their recipes. This target once
# rebuilt metricsd with its own command line and left BUILD_ID out, so every
# binary `make release` produced reported `version="unknown"` while `make httpd`
# -- what CI actually runs -- stamped it correctly. A copy of a recipe is a copy
# that drifts.
release: httpd verify isa sums

# Written inside the container, not on the host. build/ is created by the
# container as root, so on Linux — every CI runner — the host user cannot write
# into it. On macOS Docker maps ownership and hides the problem, which is
# exactly how this reached CI.
sums: image
	$(RUN) sh -c 'cd $(BUILD) && sha256sum metricsd > SHA256SUMS && cat SHA256SUMS'

shell: image
	docker run --rm -it -v "$(CURDIR)":/src -w /src $(IMAGE) bash

clean:
	rm -rf $(BUILD)

endif
