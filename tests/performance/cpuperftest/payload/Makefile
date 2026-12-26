# Rebuild the stripped 65C816 perf payload.
# Tests are generated in the snes-tests tree; this Makefile only assembles.

SNES_CPUTEST ?= $(HOME)/src/snes-tests/cputest
CA65 ?= $(HOME)/src/cc65/bin/ca65
LD65 ?= $(HOME)/src/cc65/bin/ld65

all: cputest-perf.sfc

cputest-perf.o: main.asm lorom.cfg
	$(CA65) -I $(SNES_CPUTEST) main.asm -o cputest-perf.o

cputest-perf.sfc: cputest-perf.o lorom.cfg
	$(LD65) -C lorom.cfg -o cputest-perf.sfc cputest-perf.o -m cputest-perf.map -vm

clean:
	rm -f cputest-perf.o cputest-perf.sfc cputest-perf.map
