# Programs that run inside Dom0 and DomU.
#
#   make XEN_DIST=<xen>/dist/install OUT=<dir>
#
# Only domstat and vchanlat link against Xen libraries and need XEN_DIST.

OUT      ?= ../build/bin
XEN_DIST ?= ../build/src/xen-4.20.5/dist/install

CC       ?= gcc
CFLAGS   ?= -O2 -g
CFLAGS   += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Icommon
XEN_INC  := -I$(XEN_DIST)/usr/include
XEN_LIB  := -L$(XEN_DIST)/usr/lib -Wl,-rpath-link,$(XEN_DIST)/usr/lib

COMMON   := $(OUT)/obj/util.o $(OUT)/obj/stats.o

PLAIN    := cangw ecusim canmon canlat netlat schedlat loadgen labagent
XENPROGS := domstat vchanlat

all: $(addprefix $(OUT)/,$(PLAIN) $(XENPROGS))

$(OUT)/obj/%.o: common/%.c common/*.h | $(OUT)/obj
	$(CC) $(CFLAGS) -c -o $@ $<

$(OUT)/obj:
	mkdir -p $@

$(OUT)/cangw:    gateway/cangw.c   $(COMMON)
$(OUT)/ecusim:   ecu/ecusim.c      $(COMMON)
$(OUT)/canmon:   ecu/canmon.c      $(COMMON)
$(OUT)/canlat:   bench/canlat.c    $(COMMON)
$(OUT)/netlat:   bench/netlat.c    $(COMMON)
$(OUT)/schedlat: bench/schedlat.c  $(COMMON)
$(OUT)/loadgen:  bench/loadgen.c   $(COMMON)
$(OUT)/labagent: agent/labagent.c  $(COMMON)

$(addprefix $(OUT)/,$(PLAIN)):
	$(CC) $(CFLAGS) -o $@ $^ -lm -lpthread

$(OUT)/domstat: monitor/domstat.c $(COMMON)
	$(CC) $(CFLAGS) $(XEN_INC) -o $@ $^ $(XEN_LIB) -lxenstat

$(OUT)/vchanlat: bench/vchanlat.c $(OUT)/obj/stats.o $(OUT)/obj/util.o
	$(CC) $(CFLAGS) $(XEN_INC) -o $@ $^ $(XEN_LIB) -lxenvchan -lm

clean:
	rm -rf $(OUT)

.PHONY: all clean
