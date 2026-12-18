# Raspberry Pi Wi-Fi Button

**What if the button was already in the box?** Put your hand over a Raspberry
Pi for two seconds and run a local action. I built this to change stations on
a little internet radio. Two dings and the quartet gives way to jazz.

A hand near the antenna can change the strength of the Pi’s Wi-Fi signal.
This tiny C11 library looks for the sudden, sustained dip of a cover.
The Linux command prints one line, `press`, for each accepted gesture.
Connect that output to anything you like. No GPIO wiring, extra sensor,
firmware patch, training recording or phone required.

Tested on a Raspberry Pi Zero 2 W running 64-bit Linux while streaming radio.
This is experimental. The enclosure, antenna position, access point and
driver matter. Movement can look like a press. Stick to reversible actions.

## Try it on a Pi

With the Pi connected to Wi-Fi, build with a C11 compiler, Make and Linux
development headers. Run as a normal user.

```sh
git clone https://github.com/stephansturges/raspberry-pi-wifi-button.git
cd raspberry-pi-wifi-button
make
./wifi-button wlan0
```

Leave the lid clear for about 11 seconds until you see `Ready`. Bring your
hand down quickly and hold it over the antenna end of the case for about
two seconds. Lift after `press`. The button needs both a clear lift and five
seconds before another press. Stop with Ctrl-C.

The default interface is `wlan0`. Supply the name of the connected client
interface if different. The Linux reader uses the Wireless Extensions
`SIOCGIWAP` and `SIOCGIWSTATS` read operations. It requires a valid dBm
reading. A disconnected or unsupported interface produces no presses.
If it never becomes ready, check the interface, association and driver.
Some drivers refresh their signal estimate slowly, especially on an idle
connection. Twenty reads per second does not guarantee twenty new estimates.

## Tune the feel

Start at the default 1×. If a smaller hand has trouble, try 2×. For a busy
hallway, try 0.75×. You can use any factor from 0.5 to 2.

```sh
./wifi-button --sensitivity 2 wlan0
```

This changes how much signal change and speed the filter needs relative
to the noise it measures. The two-second hold, release check and five-second
guard stay the same. A floor just above a single signal tick protects against
rounding noise, so 2× does not guarantee that half a hand will work.
Try several covers and a few walk-bys before connecting an action.

## Use the output

Only presses go to stdout. Status goes to stderr. To observe events with
timestamps, run the following command.

```sh
./wifi-button | while read -r event; do
    printf '%s %s\n' "$(date +%T)" "$event"
done
```

The program sends no probes, changes no network settings and saves no
readings. The sampler uses the current access point identifier in memory
to notice roaming. It never writes the identifier to output.

## What adapts

* Two adjacent 400 ms windows measure how fast the signal is falling.
  A rolling history of up to 24 seconds estimates the room level and
  ordinary downward movement. The most recent two seconds stay outside
  that estimate so a hand does not set its own threshold.
* The two seconds just before a change supply a closer reference. Once
  that level settles, the filter can accept a small additional dip even
  when someone is standing beside the box.
* After a two-second hold the filter compares the fit of a sudden step
  with that of a gradual fade. It checks the depth and consistency of the
  hold relative to local variation. A release must recover from the
  measured covered level. A timer alone cannot release a held button.
* There is no absolute trigger level in dBm. The reader retries while
  disconnected. Startup and access point changes start a fresh calibration.
  An interruption cancels an unconfirmed press. A confirmed hold stays
  latched across a sampling gap, so reconnecting alone cannot press again.

## Replay a signal

On Linux, `./wifi-button --replay` reads one pair per line from stdin.
Use increasing timestamps in seconds and integer dBm, sampled at 20 Hz.
Use zero for a missing reading. This example should print one press.

```sh
awk 'BEGIN {
    for (i = 0; i < 600; i++)
        printf "%.2f %d\n", i / 20, (i >= 300 && i < 365) ? -57 : -52
}' | ./wifi-button --replay
```

## Embed it

[The portable C11 filter](wifi_button.h) requires only `wifi_button.c` and
the C math library. It allocates one fixed-size object per link at startup
and does no heap allocation per reading. On the tested 64-bit Pi the object
occupies 5,968 bytes. Query `wb_bytes()` for the size on your platform.

For your own signal source, create a button with `wb_create(hz)` at 5, 10
or 20 Hz. Optionally call `wb_set_sensitivity(button, 2.0)` before the first
sample. Feed `wb_feed(button, monotonic_seconds, dbm)` at that cadence.
Call `wb_reset` on an access point change. Use only `WB_PRESS` to trigger
actions. Free the object with `wb_destroy`.

For a Linux client link, `make` also builds `libwifi_button.so`.
[The sampler](wifi_linux.h) uses a single socket and a monotonic timer.
Create the button at `WB_HZ`, open the link with `wb_radio_open` and call
`wb_wait(button, radio, WB_HZ)` in a loop. The call returns on an event or
after at most one second of ordinary sampling. Close the link with
`wb_radio_close`. See [main.c](main.c) for a complete example.

If switching a device takes time, call `wb_busy(button)` on the press,
keep sampling while it switches and call `wb_finished(button, now)` when
the action finishes or fails. Use the same monotonic clock. The five-second
guard then starts at completion. Use a single owning thread for all calls
on a given button.


## License

[MIT](LICENSE) © 2026 Stephan Sturges.
