# Raspberry Pi Wi-Fi Button

[![Cover the Raspberry Pi to change the station. Play the interactive demo.](docs/assets/share.jpg)](https://stephansturges.github.io/raspberry-pi-wifi-button/)

**What if the button was already in the box?** Put your hand over a Raspberry
Pi for two seconds and run a local action. I built this to change stations on
a little internet radio. Two dings and the quartet gives way to jazz.

A hand near the antenna can change the strength of the Pi’s Wi-Fi signal.
This tiny C11 library looks for the sudden, sustained dip of a cover.
A small logistic classifier helps it reject changes caused by movement.
The Linux command prints one line, `press`, for each accepted gesture.
Connect that output to anything you like. No GPIO wiring, extra sensor,
firmware patch, training recording or phone required.

Tested on a Raspberry Pi Zero 2 W running 64-bit Linux while streaming radio.
This is experimental. The enclosure, antenna position, access point and
driver matter. Movement can look like a press. Stick to reversible actions.

[Play the radio demo](https://stephansturges.github.io/raspberry-pi-wifi-button/) · [Adjust sensitivity](#tune-the-feel) · [Pi Zero 2 W benchmark](#benchmark)

## Try it on a Pi

With the Pi connected to Wi-Fi, build with Git, a C11 compiler, Make and Linux
development headers. Run as a normal user.

```sh
git clone https://github.com/stephansturges/raspberry-pi-wifi-button.git
cd raspberry-pi-wifi-button
make
./wifi-button --sensitivity 1 wlan0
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

The number adjusts the size and speed of the drop the filter needs relative
to the noise it measures. It also adjusts how much evidence the classifier
needs. Above 1× the button can pick out a second, sharper drop while you’re
walking up to the box. The two-second hold, release check and five-second
guard stay the same. A floor just above a single signal tick protects against
rounding noise, so 2× does not guarantee that half a hand will work.
Try several covers and a few walk-bys before connecting an action.

The radio animation shows one use of the button. The standalone command
prints the event. You supply the action, sound or radio controls.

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
* After two seconds, the filter compares a sudden step or a short settling
  movement with a gradual fade. It checks for slow changes that level off
  partway through the hold. If an approach started the timer too early,
  at higher sensitivity it can try one later edge from the same readings.
  That edge still needs a full two seconds of its own.
* If the signal keeps dipping and bouncing back, the filter asks for
  stronger evidence. This effect fades over about 12 seconds. A successful
  press adds nothing to the activity estimate. To release the button the
  signal must recover from the measured covered level.
* There is no absolute trigger level in dBm. The reader retries while
  disconnected. Startup and access point changes start a fresh calibration.
  An interruption cancels an unconfirmed press. A confirmed hold stays
  latched across a sampling gap, so reconnecting alone cannot press again.

### What the model learned

Two dips of the same size can mean different things. A hand may leave the
signal in a distinct new range. In a busy room the signal might already
have visited that range several times in the last few seconds.

The [C filter](wifi_button.c) scores five clues at the end of a possible
press. How far apart are the readings before and near the end of the hold?
Is the middle unusually weak for this room? How much time has the link
spent in other rejected dips? Does a step fit better than a fade? Did the
signal settle or bounce back? The model can veto a candidate. It can’t
skip the timing, motion or release checks.

I fitted the weights offline using regularized logistic regression on 19
cover examples from seven sessions and 23 background dips from four more.
I kept only candidates that looked more like a step than a fade, so the
model would learn from the mistakes that survive the first check.
That’s a small experiment on one radio. The weights stay fixed on the Pi.
The signal level, noise and recent activity adjust as you use it.
There’s no model download, training step or machine learning runtime.
Movement can still mimic a hand, especially when it blocks the same path
to the access point.

## Benchmark

**About 0.59% of one CPU core** at the default 20 Hz on a Raspberry Pi
Zero 2 W Rev 1.0, while it streamed internet radio over Wi-Fi.

| Standalone command | CPU, one core | Private memory | Resident memory¹ | Filter state |
| --- | ---: | ---: | ---: | ---: |
| 20 Hz, default | 0.594% | 104 KiB | 1,216 KiB | 2,880 bytes |
| 40 Hz, optional | 1.135% | 108 KiB | 1,212–1,220 KiB | 5,536 bytes |

¹ Resident memory includes shared pages. Filter state is the size of one
C object within the process. It fell from 5,976 to 2,880 bytes at 20 Hz
by storing whole signal readings as bytes and quantizing the history.
The 40 Hz build fits in less space than the original 20 Hz filter.

**Method.** 64-bit Linux 6.12.47, GCC 12.2, `-O2`, default 1× sensitivity.
Each run started a fresh process, waited for `Ready`, then measured 90 s.
The order was 20, 40, 40, 20 Hz. The four CPU times were 0.5247, 1.0015,
1.0416 and 0.5442 seconds. No presses occurred in the benchmark processes.
The table reports mean CPU time divided by wall time, plus end-of-run
memory from Linux `smaps_rollup`. It includes the command's Wi-Fi reads.
The separate radio controller, player, diagnostic reader and action
handlers are outside the measured process. Electrical power in watts was
not measured.

The extra reads can capture short changes, depending on how quickly the
driver updates its estimate. They also cost CPU. Try 20 Hz first.
To reproduce on Linux, optionally use Python 3.8+ for the measurement
script. It runs the command without connecting an action.

```sh
make wifi-button wifi-button-40
python3 benchmark.py ./wifi-button
python3 benchmark.py ./wifi-button-40
```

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
occupies 2,880 bytes in the default build. Query `wb_bytes()` for the size on your platform.

For your own signal source, create a button with `wb_create(hz)` at 5, 10
or 20 Hz. For 40 Hz, compile all translation units with `-DWB_HZ=40`. Optionally call `wb_set_sensitivity(button, 2.0)` before the first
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

## Website

The static site is in [docs](docs). Its interactive signal plot feeds
synthetic readings through a WebAssembly build of the C filter. Run
`make demo` with Zig 0.14.1 to rebuild it, then serve `docs` over HTTP.
The radio animation and its two notes work locally in the browser.

## License

[MIT](LICENSE) © 2026 Stephan Sturges. The site bundles Inter Tight and
IBM Plex Mono under the [SIL Open Font License](docs/assets/fonts).
See [notices](docs/assets/NOTICE.txt) for the WebAssembly runtime components.
