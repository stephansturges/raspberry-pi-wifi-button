CC ?= cc
CFLAGS ?= -O2
WARN = -std=c11 -Wall -Wextra -Wpedantic
LDLIBS += -lm
SRC = wifi_button.c wifi_linux.c
HEADERS = wifi_button.h wifi_linux.h

.PHONY: all clean
all: wifi-button libwifi_button.so

wifi-button: main.c $(SRC) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ main.c $(SRC) $(LDLIBS)

# Optional faster reader. Keep the standard executable and shared library intact.
wifi-button-40: main.c $(SRC) $(HEADERS)
	$(CC) $(CPPFLAGS) -DWB_HZ=40 $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ main.c $(SRC) $(LDLIBS)

libwifi_button.so: $(SRC) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -fPIC -shared $(LDFLAGS) -o $@ $(SRC) $(LDLIBS)

# Optional portable detector for replay on macOS, with no Linux sampler.
libwifi_button.dylib: wifi_button.c wifi_button.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -dynamiclib $(LDFLAGS) -o $@ wifi_button.c $(LDLIBS)

clean:
	rm -f wifi-button wifi-button-40 libwifi_button.so libwifi_button.dylib

# Optional website only. The Pi program has no dependency on Zig or WebAssembly.
.PHONY: demo
ZIG ?= zig
demo: wifi_button.c wifi_button.h
	$(ZIG) cc -target wasm32-wasi -Oz -std=c11 -s -mexec-model=reactor \
	    -Wl,--export=wb_create -Wl,--export=wb_destroy -Wl,--export=wb_set_sensitivity \
	    -Wl,--export=wb_feed -Wl,--export=wb_bytes -o docs/assets/button.wasm wifi_button.c
	chmod 644 docs/assets/button.wasm
