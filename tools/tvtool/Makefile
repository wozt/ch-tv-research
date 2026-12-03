CC=gcc
CFLAGS=-O2 -Wall $(shell pkg-config --cflags gtk+-3.0 vte-2.91)
LDLIBS=$(shell pkg-config --libs gtk+-3.0 vte-2.91)
tvtool: tvtool.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)
clean:
	rm -f tvtool
