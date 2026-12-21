CC ?= cc
CFLAGS ?= -O2
WARN = -std=c11 -Wall -Wextra -Wpedantic
LDLIBS += -lm
SRC = wifi_button.c wifi_linux.c wifi_model.c wifi_review.c
HEADERS = wifi_button.h wifi_linux.h wifi_model.h wifi_review.h

.PHONY: all clean panel
all: wifi-button libwifi_button.so

# Local calibration is optional. The ordinary listener has no web runtime.
panel: wifi-button wifi-review-fit panel-reader

panel-reader: panel_reader.c $(SRC) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ panel_reader.c $(SRC) $(LDLIBS)

wifi-button: main.c wifi_replay.h $(SRC) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ main.c $(SRC) $(LDLIBS)

wifi-review-fit: review_fit.c wifi_review.c wifi_review.h wifi_button.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ review_fit.c wifi_review.c $(LDLIBS)

# Optional faster reader. Keep the standard executable and shared library intact.
wifi-button-40: main.c wifi_replay.h $(SRC) $(HEADERS)
	$(CC) $(CPPFLAGS) -DWB_HZ=40 $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ main.c $(SRC) $(LDLIBS)

libwifi_button.so: $(SRC) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -fPIC -shared $(LDFLAGS) -o $@ $(SRC) $(LDLIBS)

# Optional portable detector for replay on macOS, with no Linux sampler.
libwifi_button.dylib: wifi_button.c wifi_button.h wifi_model.c wifi_model.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -dynamiclib $(LDFLAGS) -o $@ wifi_button.c wifi_model.c $(LDLIBS)

# Optional Linux sampler for collecting private comparison inputs.
record-room: record_room.c wifi_linux.c wifi_button.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ record_room.c wifi_linux.c wifi_button.c $(LDLIBS)

# Offline A/B replay only. No Linux Wi-Fi reader or live actions.
motion-check: motion_check.c wifi_replay.h wifi_motion.h wifi_button.c wifi_button.h wifi_model.c wifi_model.h
	$(CC) $(CPPFLAGS) -DWB_MOTION_LAB $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ motion_check.c wifi_button.c wifi_model.c $(LDLIBS)

clean:
	rm -f record-room motion-check wifi-button wifi-button-40 wifi-review-fit panel-reader libwifi_button.so libwifi_button.dylib

# Optional website only. The Pi program has no dependency on Zig or WebAssembly.
.PHONY: demo
ZIG ?= zig
demo: wifi_motion.h wifi_button.c wifi_button.h wifi_model.c wifi_model.h demo.c
	$(ZIG) cc -target wasm32-wasi -Oz -std=c11 -s -mexec-model=reactor \
	    -Wl,--export=wb_create -Wl,--export=wb_destroy -Wl,--export=wb_set_sensitivity \
	    -Wl,--export=wb_feed -Wl,--export=wb_bytes -Wl,--export=demo_start \
	    -Wl,--export=demo_fit -Wl,--export=demo_mixed -Wl,--export=demo_apply \
	    -Wl,--export=demo_hand -Wl,--export=demo_hold -Wl,--export=demo_sample -o docs/assets/button.wasm \
	    wifi_button.c wifi_model.c demo.c
	chmod 644 docs/assets/button.wasm
