# Build on the board (aarch64, vendor kernel):
#   make MPP_PREFIX=$HOME/mpp-lab/usr             without the 2D engine
#   make MPP_PREFIX=$HOME/mpp-lab/usr HAVE_RGA=1  librga (im2d API) installed in the same prefix
MPP_PREFIX ?= /usr/local
HAVE_RGA ?= 0
CFLAGS ?= -O2 -Wall -Wextra -std=gnu11 -D_GNU_SOURCE
CFLAGS += -I$(MPP_PREFIX)/include -DHAVE_RGA=$(HAVE_RGA)
LDFLAGS += -L$(MPP_PREFIX)/lib -lrockchip_mpp -lm -Wl,-rpath,$(MPP_PREFIX)/lib
ifeq ($(HAVE_RGA),1)
LDFLAGS += -lrga
endif

SRC := src/main.c src/mpp_encoder.c src/convert.c src/convert_rga.c src/pattern.c src/memsink.c
OBJ := $(SRC:.c=.o)

all: mpp-bridge

mpp-bridge: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

# lab only: compares the RGA and the CPU conversion frame by frame (tools/rga-check.c)
rga-check: tools/rga-check.c src/convert.c src/convert_rga.c src/pattern.c src/memsink.c
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDFLAGS)

clean:
	rm -f mpp-bridge rga-check $(OBJ)

.PHONY: all clean rga-check
