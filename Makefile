# xen-gateway-lab
#
#   sudo scripts/setup-host.sh   install packages (once)
#   make                         build Xen, programs and root filesystems
#   make run                     boot the lab with an interactive Dom0 shell
#   make bench                   run the test suite and plot the results

SHELL   := /bin/sh
XEN_VERSION := $(shell . ./config.sh && echo $$XEN_VERSION)

BUILD   := build
OUT     := $(BUILD)/out
BIN     := $(BUILD)/bin
XEN_DIST = $(BUILD)/src/xen-$(XEN_VERSION)/dist/install

RUN     ?= $(shell date +%Y%m%d-%H%M%S)
RESULTS := results/$(RUN)

all: rootfs

xen: $(OUT)/xen
$(OUT)/xen:
	scripts/build-xen.sh

kernel: $(OUT)/vmlinuz
$(OUT)/vmlinuz:
	scripts/fetch-kernel.sh

apps: $(OUT)/xen
	$(MAKE) -C src OUT=$(abspath $(BIN)) XEN_DIST=$(abspath $(XEN_DIST))

rootfs: apps kernel
	scripts/build-rootfs.sh domu
	scripts/build-rootfs.sh dom0

run: rootfs
	scripts/run-vm.sh shell results/manual

bench: rootfs
	python3 bench/run_bench.py --results $(RESULTS)

report:
	python3 bench/report.py $(lastword $(sort $(wildcard results/2*)))

size:
	@du -sh $(BUILD)/src $(BUILD)/kernel $(BUILD)/rootfs $(OUT) $(BIN) src bench 2>/dev/null
	@du -sh --total $(BUILD) src bench rootfs scripts | tail -n 1

clean:
	$(MAKE) -C src clean OUT=$(abspath $(BIN))
	rm -rf $(BUILD)/rootfs $(OUT)/*.cpio.gz

distclean:
	rm -rf $(BUILD)

.PHONY: all xen kernel apps rootfs run bench report size clean distclean
