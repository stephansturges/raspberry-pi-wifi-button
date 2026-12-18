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

libwifi_button.so: $(SRC) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -fPIC -shared $(LDFLAGS) -o $@ $(SRC) $(LDLIBS)

# Optional portable detector for replay on macOS, with no Linux sampler.
libwifi_button.dylib: wifi_button.c wifi_button.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -dynamiclib $(LDFLAGS) -o $@ wifi_button.c $(LDLIBS)

clean:
	rm -f wifi-button libwifi_button.so libwifi_button.dylib
