# Raspberry Pi Wi-Fi Button

[![Cover the Raspberry Pi to change the station. Train a tiny AI in your browser.](docs/assets/share-ai.jpg)](https://stephansturges.github.io/raspberry-pi-wifi-button/)

**What if the button was already in the box?** Cover the antenna end of
your Raspberry Pi for two seconds. My internet radio goes *ding, ding* and
changes station. Your Pi can run any local action you choose.

[Play the radio](https://stephansturges.github.io/raspberry-pi-wifi-button/) ·
[Train a tiny AI in your browser](https://stephansturges.github.io/raspberry-pi-wifi-button/#ai) ·
[See the recordings compared](https://stephansturges.github.io/raspberry-pi-wifi-button/#results) ·
[See the Pi Zero 2 W benchmark](#benchmark)

A hand can cause a sudden dip in the signal strength of your existing Wi-Fi
connection. This C11 program listens for that dip. No GPIO wiring, extra
sensors, firmware patches or cloud service. The command prints `press`.
You supply the action.

* **Classic** starts with a short automatic calibration. This is the original
  [rule-based detector](https://github.com/stephansturges/raspberry-pi-wifi-button/tree/d223e4a).
  Start here if a firm cover works well.
* **Local AI** learns what movement around *your* Pi looks like so you can
  try a lighter touch. You collect hands-off examples. The Pi trains and
  runs a tiny time-series classifier in C. You can switch back at any time.

This is an experiment. A person walking past can look just like a hand.
Very light or repeated covers can be missed. Use reversible actions and
try it with people moving around before wiring it to anything important.

## Try it on a Pi

Connect to Wi-Fi. With Git, Make, a C11 compiler and Linux development
headers installed, run as a normal user in a writable directory.

```sh
git clone https://github.com/stephansturges/raspberry-pi-wifi-button.git
cd raspberry-pi-wifi-button
make
./wifi-button
```

In a terminal, choose **Classic**, **AI** or **Train**, then enter one
sensitivity number. Press Enter twice to start Classic at 1×. When you
see `Ready` after about 11 seconds, cover the case quickly, hold for two
seconds, then lift. Look for one `press`. The button waits for a lift and
at least five seconds before accepting another cover. Stop with Ctrl-C.

For scripts, select a mode directly. Piping the output skips the menu.
The default mode is Classic and the default interface is `wlan0`.

```sh
./wifi-button --mode classic --sensitivity 1 wlan0
```

## Train on your room

```sh
./wifi-button --mode ai --sensitivity 2 wlan0
```

In an interactive terminal, the first run guides you through training.
Leave the Pi in its usual spot doing its usual work, such as streaming music.

1. Press Enter to start. **Leave the case uncovered.** Walk past, approach,
   stand close and move away. Let other people move around normally.
2. Watch the sample count and useful dips. These are movements that lasted
   long enough to resemble a button press. Quiet time alone may produce none.
3. Press Enter to finish whenever you like. If you have enough examples, AI
   starts listening. Otherwise your progress is saved. Add more movement or
   choose a lower sensitivity.

The model lives in `wifi-button.model` in the current directory. Each training
session adds to it. Use a different `--model FILE` for another room, sample
rate or fresh start. Use the same path for training and listening. One writer
at a time. Stop any other action listener while training and restart it to
load the updated model. Training itself never emits a press.

### Tune the feel

Use any sensitivity from **0.5 to 2**. Higher values accept weaker evidence
and need more examples of ordinary movement in AI mode. These minimums are
practical starting points. They do not guarantee accuracy.

| Sensitivity | Minimum useful AI dips | Suggested hands-off recording |
| --- | ---: | --- |
| 0.5–1× | 2 | A few minutes |
| Above 1–1.5× | 4 | Around 10 minutes |
| Above 1.5–2× | 8 | 30 minutes or longer |

There is no recording time limit. Try multiple sessions at different times
of day. More varied movement can help, though a larger set can also teach
the model to reject real touches. Try a walk-by and several light covers.
If it fires on its own, turn the sensitivity down or train on that activity.
If you accidentally trained on hand covers, start a new profile.

### Record now, listen later

```sh
# Add as much hands-off data as you like. Enter ends an interactive session.
./wifi-button --train --sensitivity 2

# Or add a timed half hour. Ctrl-C finishes the capture early.
./wifi-button --train --seconds 1800 --sensitivity 2

# Use the saved model, or switch back without deleting it.
./wifi-button --mode ai --sensitivity 2
./wifi-button --mode classic
```

The terminal shows valid samples, useful dips and a countdown for timed
sessions. Open-ended sessions estimate time to the minimum after two new
useful dips. The estimate changes as people move. Keep recording past the
minimum if you like. An incomplete profile returns status 2. A missing,
damaged or incompatible profile cannot silently activate another detector.

At 20 Hz a half hour provides about 36,000 readings. The Pi updates its
training statistics as they arrive, so stopping a long session still takes
only a small, fixed-size calculation. Replaying a saved file takes longer
as its sample count grows. The terminal estimates remaining time for a
regular file and reports actual processing and fit times at the end.

## How it works

Both modes compare adjacent 400 ms windows against up to 24 seconds of
recent signal history. The latest two seconds stay outside the baseline.
The detector checks the speed of the drop, compares a step with a gradual
fade and waits for a full hold. There is no absolute trigger level in dBm.

Classic adjusts the required depth and speed. AI starts with sensitive
candidate detection, then applies the sensitivity dial to a learned score.
It can give a sharper second drop during an approach its own full hold.
After release, a clean repeat can use the level just before that touch
while the previous one is still in the history.

### Inside the tiny model

The [filter](wifi_button.c) turns four seconds of readings into twenty
200 ms medians. Seven features describe separation before and after the
drop, how unusual the low is, recent activity, step versus drift, settling,
a late fall and the approach. AI can veto a candidate. It cannot skip the
hold, release or cooldown.

The [trainer](wifi_model.c) combines local negative examples with a few
idealized cover and background patterns. It fits a class-balanced,
regularized linear classifier with nonnegative slopes and a bias. This is
why you can teach it with background movement alone. It uses no downloaded
weights, Python or ML runtime. The eight coefficients stay fixed between
training sessions. The short-term signal estimates keep adapting.

During training at 10 Hz or higher, the Pi also checks the same dip one
sample earlier. If both views look like plausible presses, the original
gets 75% of the weight and the shifted view gets 25%. They still count
as one example. This timing augmentation costs nothing while listening.
It preserved the recorded light covers, though the alternate sampling
phase below still fooled it.

Training keeps sums of products of the features, so it can extend the fit
without storing a trace. The profile on the tested Pi is **380 bytes**,
including those statistics, the fitted weights and a checksum. The file
is private by default and intended for the same machine. The listener
never writes readings or access point identifiers. It makes no network
probes and changes no Wi-Fi settings.

## Benchmark

Measured on a Raspberry Pi Zero 2 W Rev 1.0, 64-bit Linux 6.12.47, GCC
12.2, `-O2`, while streaming internet radio. Training from 36,001 saved
readings at 20 Hz took **0.32 seconds** including replay. The final fit
and save took **0.3 ms** for the measured 26 useful dips.

After replacing the per-reading buffer shifts with a ring and using
integer histogram bins, the AI filter went from **9.47 to 5.62 µs per
reading** at 2×. These are medians of five timed batches of two passes
over the same 36,001 readings on the Pi. This measures processing only.
State grew from 2,976 to 3,072 bytes at 20 Hz and from 5,632 to 5,832 at
40 Hz.

In a side-by-side 90-second measurement on the same streaming Pi at
20 Hz and 2×, both listeners used the same AI profile. Including Wi-Fi
reads, the earlier command used **0.586%** of one core and this build
used **0.547%** (128 KiB private, 1,432 KiB resident). Neither fired.
This one run measures CPU use. We did not measure power in watts.

The original comparison across modes and rates below comes from the earlier [5c9b513 build](https://github.com/stephansturges/raspberry-pi-wifi-button/tree/5c9b513).

| Mode | CPU, one core | Private memory | Resident memory |
| --- | ---: | ---: | ---: |
| Classic 1× · 20 Hz | 0.577% | 88 KiB | 1,424 KiB |
| Local AI 2× · 20 Hz | 0.571% | 128 KiB | 1,432 KiB |
| Classic 1× · 40 Hz | 1.077% | 92 KiB | 1,432 KiB |
| Local AI 2× · 40 Hz | 1.129% | 132 KiB | 1,436 KiB |

Four independent listeners sampled the same link concurrently for 90 s
each after `Ready`. No presses occurred in the four measurement runs.
The figures include Wi-Fi reads. CPU comes from each
process’s Linux scheduler time, memory from `smaps_rollup`. Resident memory
includes shared pages. Small differences between runs are normal. The radio,
action handlers and benchmark script are separate. Electrical power in watts
was not measured. More reads can return the same driver estimate.

To reproduce, use Python 3.8+ for the optional measurement script. Train
once per sample rate if testing AI. The script runs no actions.

```sh
make wifi-button wifi-button-40
python3 benchmark.py ./wifi-button
python3 benchmark.py ./wifi-button --mode ai --sensitivity 2
python3 benchmark.py ./wifi-button-40
./wifi-button-40 --train --model fast.model --sensitivity 2
python3 benchmark.py ./wifi-button-40 --mode ai --model fast.model --sensitivity 2
```

### Does training help?

In [three hands-off replays](https://stephansturges.github.io/raspberry-pi-wifi-button/#results)
from one Pi Zero 2 W, Local AI made fewer mistakes on two and tied on the
third. Nobody touched the Pi, so every press was a mistake.

| Recording | Classic at 2× | Local AI at 2× |
| --- | ---: | ---: |
| Busy room, 20 min | 9 | 0 |
| Later that day, 15 min | 1 | 0 |
| Nobody nearby, 8 min | 0 | 0 |

We trained once on the first ten minutes of the busy room (eight useful
dips). We replayed the remaining twenty minutes and two other recordings
with that same profile, starting both modes fresh each time at 20 Hz.
These clips informed development. They can't tell us how often the button
will work in another room.

With a full 30-minute profile, another sampling phase of an overlapping
recording still produced a false press. The first live AI version missed
repeated light covers, which led to the local reference check above.
Both covers in our live check before adding timing augmentation changed
the station.

## Use the output

Only presses go to stdout. Status and training progress go to stderr.

```sh
./wifi-button --mode classic | while read -r event; do
    printf '%s %s\n' "$(date +%T)" "$event"
done
```

The Linux reader uses Wireless Extensions `SIOCGIWAP` and `SIOCGIWSTATS`.
It needs a connected client link and a driver reporting valid dBm readings.
It keeps trying through a disconnect. A change of access point restarts
calibration. An interrupted, unconfirmed hold is cancelled. A confirmed
hold stays latched across a sampling gap. If you never see `Ready`, check
the interface name, association and driver.

## Replay a signal

On Linux, use increasing seconds and integer dBm, one pair per line from
stdin at the build rate. Use zero for a missing reading. This Classic
example should print one press.

```sh
awk 'BEGIN {
    for (i = 0; i < 600; i++)
        printf "%.2f %d\n", i / 20, (i >= 300 && i < 365) ? -57 : -52
}' | ./wifi-button --replay
```

To learn from a hands-off file, use `./wifi-button --train --replay < room.txt`.
Check a separate recording with `./wifi-button --mode ai --replay < test.txt`.
Match sensitivity and profile path when comparing runs.

## Embed it

[The portable detector](wifi_button.h) needs `wifi_button.c` and the C math
library. Allocate once with `wb_create(hz)` at 5, 10 or 20 Hz. For 40 Hz,
compile all translation units with `-DWB_HZ=40`. Call `wb_set_sensitivity`
before sampling. Use `wb_bytes()` to check the state size. No allocations
are needed per reading.

For AI, also compile [wifi_model.c](wifi_model.c). Attach a zero-initialized
`struct wb_training` via `wb_start_training`, feed the background, then
call `wb_fit`. Attach the model to a fresh button with `wb_set_model`.
Check each return value. The training object must outlive the training
button. The listening button copies the model. See [main.c](main.c) for
saving, loading and extending local profiles.

Call `wb_feed(button, monotonic_seconds, dbm)` at the selected cadence and
`wb_reset` on roaming. Act only on `WB_PRESS`. For slow actions, call
`wb_busy` at the press, keep sampling, then call `wb_finished(button, now)`
on completion. This starts the five-second guard when the action finishes.
Use the same clock, one owning thread per button, and `wb_destroy` to free it.

On Linux, `make` also builds `libwifi_button.so`. Use the [Linux reader](wifi_linux.h)
with a button at `WB_HZ`, `wb_radio_open`, `wb_wait` and `wb_radio_close`.

## Website

[GitHub Pages](docs) runs the C filter and trainer on simulated signals.
The interactive lab trains a fresh model inside the browser. The hand
animation and double chime are local too. Use `make demo` with Zig 0.14.1
to rebuild the WebAssembly asset, then serve `docs` over HTTP.

## License

[MIT](LICENSE) © 2026 Stephan Sturges. The bundled fonts use the
[SIL Open Font License](docs/assets/fonts). See [runtime notices](docs/assets/NOTICE.txt).
