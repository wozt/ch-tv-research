# tvfac - FactoryManager binder client for CHiQ U43H7L
# Build (ARM, for the TV's /Customer partition):
#   make            # needs clang++ with ARM target (no arm-g++ installed)
# The binary links libfactorymanager.so + libmdroid.so, both present in /mslib
# on the TV. Deploy as /Customer/tvfac, then run from a root shell (UART or ssh).

CXX ?= clang++
TVFAC_LIB ?= /tmp/tvfac_lib   # dir containing libfactorymanager.so + libmdroid.so

all: tvfac

tvfac: tvfac.cpp
	$(CXX) -O2 --target=arm-linux-gnueabihf -nostdinc++ \
	  -o $@ $< -L$(TVFAC_LIB) -lfactorymanager -lmdroid \
	  -fuse-ld=lld -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
	  -Wl,-rpath,/mslib -nodefaultlibs -lc

clean:
	rm -f tvfac

.PHONY: all clean
