# Build on the board (aarch64, vendor kernel):
#   make MPP_PREFIX=$HOME/mpp-lab/usr
MPP_PREFIX ?= /usr/local
CFLAGS ?= -O2 -Wall -Wextra -std=gnu11 -D_GNU_SOURCE
CFLAGS += -I$(MPP_PREFIX)/include
LDFLAGS += -L$(MPP_PREFIX)/lib -lrockchip_mpp -lm -Wl,-rpath,$(MPP_PREFIX)/lib

SRC := src/main.c src/mpp_encoder.c src/convert.c src/pattern.c src/memsink.c
OBJ := $(SRC:.c=.o)

all: mpp-bridge

mpp-bridge: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f mpp-bridge $(OBJ)

.PHONY: all clean
