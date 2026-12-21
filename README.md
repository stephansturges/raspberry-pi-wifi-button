# Raspberry Pi Wi-Fi Button

[![Turn a two-second cover into a button press with your Pi’s Wi-Fi.](docs/assets/share-button.jpg)](https://stephansturges.github.io/raspberry-pi-wifi-button/)

**What if the button was already in the box?** Cover the antenna end of
your Raspberry Pi for two seconds. The listener prints one line, `press`.
[Connect it to your app](#use-the-output) to start a timer, advance a slide
or toggle a light.

[Try a button press](https://stephansturges.github.io/raspberry-pi-wifi-button/) ·
[Train a tiny AI in your browser](https://stephansturges.github.io/raspberry-pi-wifi-button/#ai) ·
[See the recordings compared](https://stephansturges.github.io/raspberry-pi-wifi-button/#results) ·
[See the Pi Zero 2 W benchmark](#benchmark)

A hand can cause a sudden dip in the signal strength of your existing Wi-Fi
connection. This C11 program listens for that dip. No GPIO wiring, extra
sensors, firmware patches or cloud service. You can also [embed the C
library](#embed-it) and handle `WB_PRESS` directly.

* **Classic** starts with a short automatic calibration. This is the original
  [rule-based detector](https://github.com/stephansturges/raspberry-pi-wifi-button/tree/d223e4a).
  Start here if a firm cover works well.
* **Local AI** learns what movement around *your* Pi looks like so you can
  try a lighter touch. You collect hands-off examples. The Pi trains and
  runs a [seven-input ridge classifier](#what-kind-of-ai-is-it) in C. You can switch back at any time.
* **[Optional local panel](#calibrate-from-your-phone)** shows the live signal
  on another screen. Record the room, practice silent covers and teach a
  second, tiny classifier which dips you meant.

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

## Calibrate from your phone

On the Linux device with the Wi-Fi antenna, use a regular account. Stop any
other action listener on that interface first. The optional panel uses Python
3.9 or newer, its standard library and the `ip` command. The reader and both
trainers run locally in C. No package manager, account or browser build step
is needed for the panel. The standalone panel previews button presses
without running actions. Close it and run the listener to use your settings.

```sh
make panel
python3 -IBS calibrate.py wlan0
```

Open the full temporary **Local** link printed in the terminal. If the
`.local` name fails, try **Direct** on the same Wi-Fi. Opening the address
without its key only checks reachability. **Connect a phone** shows the
numeric link as a QR code when the device has `libqrencode.so.4`, plus copy
buttons for both links. A second connected address confirms that the other
screen got through. Guest networks sometimes isolate clients.

1. **Live signal** shows the last 20 seconds. Leave the device clear until
   **Button ready** appears. **Checking dip** means the button is waiting
   for a hold. **Press detected** flashes for three seconds and marks that
   instant on the chart. **Filtered out** means the personal filter vetoed
   a candidate. Switch between **Smooth** and **Raw** to inspect the trace.
   Both views leave gaps in place. Detection and the dBm readout always use
   the original readings. **Stability** shows their 10th to 90th percentile
   spread in dB. Lower is steadier. It stays blank while offline or with
   fewer than 40 valid readings. Choose **Apply sensitivity** to save a
   setting from 0.5× to 4×. Above 2× is experimental.
2. **Room noise** means fluctuations in Wi-Fi strength. There is no microphone.
   Walk past and move around normally without covering the case. Pick a timer
   or stop whenever you like. With a saved room profile or a draft, choose
   **Continue recording background** above the chart. The page shows saved
   readings and draft additions separately. Each session adds to the draft
   and keeps the existing profile active until you confirm the update.
   Stopping saves a draft. Choose **Use this recording** to review what
   will change. **Enable room AI** switches Classic to AI.
   **Update room AI** adds the draft to what your button learns to ignore.
   Both keep your saved sensitivity and personal labels. Leave the button
   clear for about 11 seconds as it recalibrates. **Undo last calibration**
   restores the previous profile and sensitivity. Discard a draft if
   someone deliberately covered the device.
3. **Practice covers** records button decisions for review. Try a light, quick cover for two seconds,
   lift and let the button rearm. **Was that you?** shows up to ten of
   today's most recent candidates, newest first. The list resets at midnight
   on the device. **New only** shows unanswered cards within that same ten.
   Choose **Cover**, **Accident** or **Unsure**. Use **All today** to revisit
   an answer. Older labels stay available for training and checking.
4. **Train & compare** uses the recorded labels on this device. Check both
   the examples used to fit it and the ones you kept separate. The panel
   refuses to apply a new filter that misses a checking example. If the
   training signals overlap, it explains why and shows how your current
   filter scores. Nothing changes. Unknown and unsure labels are ignored.
   You can restore the previous filter or go back to room AI alone.

The page uses the logo, hand illustration and fonts bundled in `docs/assets`.
Keep that folder with the source when copying the project to a device.
The panel works without internet access.

Keep the terminal and a screen open. Recording stops after 30 seconds with
no connected screen. Use the power icon to close the panel for everyone.
It also exits after ten minutes without a connected screen. Now start
the normal listener with the saved settings, from the same directory.

```sh
python3 -IBS calibrate.py --listen wlan0
```

This replaces Python with the native `wifi-button` process. Only accepted
presses print `press`. Reopen the panel by stopping that process and
running the first command again. The plain `./wifi-button` commands below
continue to use their own explicit settings.

**Privacy.** The panel binds to the selected interface's private IPv4
address. It accepts local subnet clients with the temporary control link.
HTTP is unencrypted. Use a trusted LAN and keep the link private. The
panel never changes firewall or router settings. Training keeps compact
statistics. Review keeps small signal traces and answers. The private
`.button/` folder holds these files. You can choose a different private
directory with `--data` on both commands. Keep it out of version control.

### What do the labels teach it?

The optional personal filter is a **linear classifier**. It compares the
speed of the initial drop, how distinct the held signal is from the
preceding signal and how much the signal continues to fall. All three are
measured relative to local noise. To count as further settling, the extra
drop has to persist in at least three of four 200 ms intervals around the
middle of the hold. That keeps a brief trough from earning extra credit.
When several dips have just failed the gesture checks, the filter asks
for stronger evidence. It allows one hold's worth of movement as you
approach, then discounts the three inputs by up to half. That discount
fades as the link settles. Successful covers do not add to it.

The C trainer searches 153 nonnegative weight combinations for the
widest gap between intended and accidental
presses. It saves three weights and a cutoff. It needs at least two of
each label and declines to fit overlapping examples.

The filter can veto a candidate after the room detector accepts it. A
gesture that never reached that stage cannot be recovered by labelling.
The comparison only covers the saved candidates. Set aside examples from
another time of day to see whether it generalizes. For a direct CLI call
with a learned profile, use the same sensitivity you selected in the panel.

```sh
./wifi-button --mode ai --model .button/wifi-button.model \
  --review .button/wifi-button.review --sensitivity 2 wlan0
```

## Train on your room

```sh
./wifi-button --mode ai --sensitivity 2 wlan0
```

In an interactive terminal, the first run guides you through training.
Leave the Pi in its usual spot with its normal workload and Wi-Fi traffic.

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

Use any sensitivity from **0.5× to 4×**. Higher values accept weaker evidence
and need more examples of ordinary movement in AI mode. These minimums are
practical starting points. They do not guarantee accuracy.

| Sensitivity | Minimum useful AI dips | Suggested hands-off recording |
| --- | ---: | --- |
| 0.5–1× | 2 | A few minutes |
| Above 1–1.5× | 4 | Around 10 minutes |
| Above 1.5–2× | 8 | 30 minutes or longer |
| Above 2–2.5× | 12 | Include different kinds of movement |
| Above 2.5–3× | 16 | Try several busy periods |
| Above 3–3.5× | 20 | Include different times of day |
| Above 3.5–4× | 24 | Include different times of day |

**Above 2× is experimental.** Ordinary movement may trigger a press.
In AI mode a higher setting lowers the score needed to accept a candidate.
It keeps the same initial dip check, two-second hold, release check and
optional personal filter. Try silent practice before connecting an action.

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

### What kind of AI is it?

**A ridge classifier with seven inputs and one score.** Think of it as a
tiny scorecard your Pi learns to fill in. A sudden drop gets points.
A slow fade or a signal that bounces back can lose points. Turn up
sensitivity and a smaller score is enough. The Pi still checks that you
held your hand there and lifted it before another press.

The [C filter](wifi_button.c) turns four seconds of Wi-Fi into twenty
200 ms medians. It estimates gradual movement before the dip and flattens
that part of the signal. It freezes the correction during the hold.
Seven clues describe the size of the drop, how unusual the low is, recent
movement, step versus drift, settling, a late fall and the approach.

#### How does it learn without asking you to press?

The Pi records ordinary movement as negative examples. During training it
also overlays two simulated hand shapes on real four-second windows from
your room. One lands gently. The other drops quickly and holds. The mean
of the usable mixtures contributes a small local example alongside the
built-in cover patterns. Only real room dips count toward the minimum.

The [trainer](wifi_model.c) uses class-balanced ridge regression, with
nonnegative weights on the signed clues and a learned bias. It fits those
eight numbers in C. At 10 Hz or higher it can also look at each room dip
one sample earlier. The original gets 75% of the weight and the shifted
copy gets 25%. They count as one example.

The **380-byte profile** holds running statistics, a summary of mixed
covers and a checksum. The Pi reconstructs the weights when loading it.
Earlier profiles still load. To use background mixing with an existing
profile, add a training session. Back it up first if you plan to use the
old program again, as the new file format is version 2. Recordings and
network identifiers stay out of the profile.

## Benchmark

Measured before the channel guard on a Raspberry Pi Zero 2 W Rev 1.0, 64-bit Linux 6.12.47, GCC
12.2, `-O2`, with a background audio stream. The **whole listener** used
**0.568% of one core** at 20 Hz and AI 2×. That includes asking the Wi-Fi
driver for the signal. We didn't measure electrical power in watts.

| Same Pi, same profile | [Earlier release](https://github.com/stephansturges/raspberry-pi-wifi-button/tree/4547f28) | [Optimized reader](https://github.com/stephansturges/raspberry-pi-wifi-button/tree/ac99a4b) |
| --- | ---: | ---: |
| Filter only, per reading | 5.65 µs | **3.36 µs** |
| Filter state, 20 Hz | 3,072 B | **2,784 B** |
| Filter state, 40 Hz | 5,832 B | **5,272 B** |
| Train on 36,001 saved readings | 0.35 s | **0.19 s** |
| Listener CPU, one core | 0.577% | 0.568% |
| Private / resident memory | 132 / 1,436 KiB | 136 / 1,440 KiB |

The filter reuses one histogram, stores half-tick medians in bytes and
remembers the previous window's median. It used **41% less processing time**
on an in-memory replay. We timed five batches of two passes over the same
half hour of readings and took the median. Separately, we timed three
training replays including text parsing, fitting and saving. The 26 room
dips and 261 mixed covers produced a byte-identical profile on both builds.

The two command-line listeners then sampled the same live link concurrently
for 90 seconds after readiness. Neither fired. The small differences in
whole-process CPU and memory are within ordinary run-to-run variation.
Reading signal strength from the Wi-Fi driver accounts for most of the work.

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
includes shared pages. Small differences between runs are normal. Other apps,
action handlers and the benchmark script are separate. Electrical power in watts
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

One sampling alignment of an overlapping recording still produced a
false press on the previous build. With the full 30-minute profile,
this version ignored it at both alignments and detected both confirmed
light covers on replay. A stress test with 72 noisy variations of those
two covers went from 51 to 54 detections. Those are synthetic variations
of two events. The changes include both training and filter rules.

## Compare two trainers

**Can we learn more by simulating a moving hand?** The optional
[offline experiment](motion_check.c) trains two ridge classifiers on one
hands-off file. The standard trainer uses its two simple shapes. The
alternative adds [a moving shadow](wifi_motion.h) to the raw readings
before computing medians. A smooth curve controls the landing, settling
and lift. We mix the shadow with the signal in power units, then round
back to whole dBm. This is a toy model of movement over the antenna.

Use two separate hands-off recordings from the same setup, both at 20 Hz.
The first needs enough movement to train at your chosen sensitivity.
Reserve the second for evaluation. Supply one timestamp in seconds and
one negative integer dBm value per line, separated by whitespace. Use
continuous recordings without link gaps, with at least 45 seconds for
evaluation. On Linux you can collect them with the optional recorder.
It writes only elapsed seconds and dBm to standard output. Leave the case
uncovered during both runs, walk around and vary the activity. Keep the
recordings private. The repository ignores `.rssi` files.

```sh
make record-room
umask 077
./record-room 600 wlan0 > train.rssi
./record-room 300 wlan0 > check.rssi
```

With those files, run the comparison on Linux or macOS with a C11 compiler.
If training needs more examples, record a longer training clip with
more movement or use a lower sensitivity.

```sh
make motion-check
./motion-check train.rssi check.rssi 98721 2
```

The last two arguments are an optional seed and sensitivity. The tool
saves no profile, takes no actions and needs no Wi-Fi hardware. It
runs the check file once untouched, then five times with different
simulated covers. Both models see identical readings on each pass.

A detection counts once per completed cover from 1.9 seconds after
descent starts until 0.25 seconds after lift starts. Earlier triggers
during descent or hold count as early. Other unwanted triggers count as
extra. The simulation allows 1.15 seconds for an action to finish before
the five-second guard. In training the model sees the landing and hold.
The full replay also tests lift and rearming.

| Check signal | Seed | Standard | Motion |
| --- | ---: | ---: | ---: |
| Busy room, 20 min | 98721 | 248/418 | 249/418 |
| Later, 15 min | 21560 | 119/310 | 119/310 |
| Quiet room, 8 min | 14779 | 82/163 | 82/163 |
| Fresh quiet recording, 7 min 48 s | 121017 | 81/159 | 81/159 |
| Empty house, 10 min | 181703 | 128/205 | 127/205 |
| **Total** | | **658/1,255** | **658/1,255** |

Both trained at 2× on the same first ten minutes of the busy-room
recording. Each made **zero** presses on all five untouched clips.
On the simulated passes each triggered 21 times too early and 5 extra
times. Motion gained one detection in the busy room and lost one in
the empty house. An earlier draw sequence favored the standard trainer
by four on the first three clips.

The backgrounds repeat, and generated covers can't establish real
touch accuracy. Both trainers also detected the same ten tagged touches
in four earlier development recordings. We kept the standard trainer.
The experimental trainer is excluded from the live listener.
[Try a new hand in your browser](https://stephansturges.github.io/raspberry-pi-wifi-button/#experiment).

## Use the output

Each accepted cover produces exactly one `press` line on standard output.
The listener flushes it immediately. Status and training progress go to
standard error. Holding your hand in place produces no repeats, and lifting
it produces no second line.

Your app decides what a press means. For example, this shell loop keeps
an on/off state and prints the new value after each press.

```sh
state=off
./wifi-button --mode classic wlan0 | while IFS= read -r event; do
    [ "$event" = press ] || continue
    if [ "$state" = off ]; then state=on; else state=off; fi
    printf '%s\n' "$state"
done
```

Replace `printf` with your own handler. To use the calibration panel’s
saved settings, replace the command before the pipe with
`python3 -IBS calibrate.py --listen wlan0`. In C, handle the
[`WB_PRESS` event](#embed-it) in your own loop.

### Wi-Fi requirements

The Linux reader uses Wireless Extensions `SIOCGIWAP` and `SIOCGIWSTATS`.
It needs a connected client link and a driver reporting valid dBm readings.
It keeps trying through a disconnect. A change of access point restarts
calibration. An interrupted, unconfirmed hold is cancelled. A confirmed
hold stays latched across a sampling gap. If you never see `Ready`, check
the interface name, association and driver.

### When the router changes channel

A router can switch channels while the Pi stays connected. A sudden change
in signal strength can then look like a hand. When the driver supplies
`SIOCGIWFREQ`, the reader checks the channel about once per second on a
steady link, on sharp jumps and just before a press. It reads the current
connection without scanning or changing your Wi-Fi settings.

Both modes cancel a gesture that spans a reported channel switch. They
keep the learned noise, the model and the five-second guard. After about
2.4 seconds of fresh readings the filter can recognize a new two-second
cover. A confirmed press still needs a lift. If a cover coincides with
a switch, lift and try again. A driver that supplies only signal strength
cannot flag channel changes. Ordinary signal fluctuations on one channel
can still cause false presses.

## Replay a signal

On Linux, use increasing seconds and integer dBm, one pair per line from
stdin at the build rate. Use zero for a missing reading. If you recorded a
channel switch on the same access point, append `retune` to that reading,
as in `15.00 -57 retune`. This Classic example should print one press.

```sh
awk 'BEGIN {
    for (i = 0; i < 600; i++)
        printf "%.2f %d\n", i / 20, (i >= 300 && i < 365) ? -57 : -52
}' | ./wifi-button --replay
```

Adding the marker to the first reading of the dip at 15 seconds should
suppress that press. The offline `motion-check` comparison requires
uninterrupted recordings on one channel.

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
`wb_reset` on roaming. On the first reading after a channel change on the
same access point, call `wb_retune(button, monotonic_seconds, dbm)` in
place of `wb_feed`. Treat `WB_RETUNED` as a cancellation of any pending
action. The Linux `wb_wait` loop handles this automatically.

Act only on `WB_PRESS`. For slow actions, call
`wb_busy` at the press, keep sampling, then call `wb_finished(button, now)`
on completion. This starts the five-second guard when the action finishes.
Use the same clock, one owning thread per button, and `wb_destroy` to free it.

On Linux, `make` also builds `libwifi_button.so`. Use the [Linux reader](wifi_linux.h)
with a button at `WB_HZ`, `wb_radio_open`, `wb_wait` and `wb_radio_close`.

## Website

[GitHub Pages](docs) runs the C filter and trainer on simulated signals.
The chart draws simulated hands from the C generator. The interactive lab trains a fresh standard model inside the browser. The hand
animation, press counter and double chime run only in the demo. Use `make demo` with Zig 0.14.1
to rebuild the WebAssembly asset, then serve `docs` over HTTP.

## License

[MIT](LICENSE) © 2026 Stephan Sturges. The bundled fonts use the
[SIL Open Font License](docs/assets/fonts). See [runtime notices](docs/assets/NOTICE.txt).
