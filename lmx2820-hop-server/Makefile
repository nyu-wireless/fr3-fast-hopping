# SPDX-License-Identifier: GPL-3.0-or-later
# make              build lmxhop on the front end's own board
# make CC=arm-linux-gnueabihf-gcc   cross-compile it on a PC (32-bit ARM, as on a Zynq-7000)
CC      = gcc
CFLAGS ?= -O2 -Wall

lmxhop: lmxhop.c
	$(CC) $(CFLAGS) -o $@ $< -lm

clean:
	rm -f lmxhop

.PHONY: clean
