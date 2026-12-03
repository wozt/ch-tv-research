# dfbtest - DirectFB overlay PoC for CHiQ U43H7L (MStar m7322)
#
# Build notes (see findings.md "DirectFB overlay — WORKING PoC"):
# - Headers: DirectFB 1.4.3 (snapshot.debian.org), extracted at
#   /tmp/DirectFB-1.4.3/{include,lib}
# - TV rootfs (squashfs) extracted at /tmp/rfs/root — provides libc-2.18.so
#   which we link against so the binary runs on the TV's glibc 2.18.
# - MSLib extracted at /tmp/mslib — provides libdirectfb-1.4.so.0 etc.
# - Runtime: LD_LIBRARY_PATH must include /config (libMMAPInfo.so).

CC      = arm-linux-gnueabihf-gcc
DFB_INC = /tmp/DirectFB-1.4.3/include
DFB_LIB = /tmp/DirectFB-1.4.3/lib
MSLIB   = /tmp/mslib
RFS_LIB = /tmp/rfs/root/lib

CFLAGS  = -O2 -I$(DFB_INC) -I$(DFB_LIB)
LDFLAGS = -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
          -L$(MSLIB) -L$(RFS_LIB) \
          -Wl,-rpath,/mslib \
          -Wl,-rpath-link,$(MSLIB) -Wl,-rpath-link,$(RFS_LIB) \
          -ldirectfb-1.4 -lfusion-1.4 -ldirect-1.4 -lz -lm -ldl -lpthread -lrt \
          $(RFS_LIB)/libc-2.18.so

all: dfbtest2

dfbtest2: dfbtest2.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f dfbtest2

.PHONY: all clean
