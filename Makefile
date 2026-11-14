CC ?= gcc
CFLAGS ?= -O2 -Wall
MINGW ?= i686-w64-mingw32-gcc

all: top2013d libusb0_x86.dll

top2013d: top2013d.c
	$(CC) $(CFLAGS) -o $@ $< $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null || echo -lusb-1.0)

libusb0_x86.dll: shim.c shim.def
	$(MINGW) -shared -o $@ shim.c shim.def -lws2_32

clean:
	rm -f top2013d libusb0_x86.dll

.PHONY: all clean
