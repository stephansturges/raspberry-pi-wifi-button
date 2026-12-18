#!/usr/bin/env python3
"""Measure the standalone Linux process while it listens. Runs no actions."""
import argparse
import os
from pathlib import Path
import select
import subprocess
import time


def measure(binary, interface, seconds, mode, model, sensitivity):
    print(binary.name, subprocess.check_output(
        [str(binary), '--help'], text=True).splitlines()[-1], flush=True)
    command = [str(binary), '--mode', mode, '--sensitivity', str(sensitivity)]
    if model:
        command.extend(['--model', str(model)])
    print(f'{mode}, {sensitivity:g}x', flush=True)
    with subprocess.Popen([*command, interface], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE) as proc:
        try:
            base = Path('/proc') / str(proc.pid)

            def clock():
                # The command is single threaded. schedstat is scheduled
                # execution time in ns, excluding sleep and run queue time.
                return time.monotonic_ns(), int((base / 'schedstat').read_text().split()[0])

            deadline = time.monotonic() + 40
            log = b''
            while b'Ready\n' not in log:
                left = deadline - time.monotonic()
                if left <= 0 or not select.select([proc.stderr], [], [], left)[0]:
                    raise SystemExit('No Ready signal. Check the Wi-Fi link and driver.')
                chunk = os.read(proc.stderr.fileno(), 4096)
                if not chunk:
                    raise SystemExit(log.decode(errors='replace'))
                log += chunk
            start, cpu = clock()
            time.sleep(seconds)
            end, done = clock()
            if done <= cpu:
                raise SystemExit('No scheduler time available on this kernel.')
            memory = {}
            for line in (base / 'smaps_rollup').read_text().splitlines():
                key = line.split(':')[0]
                if key in ('Rss', 'Private_Clean', 'Private_Dirty'):
                    memory[key] = int(line.split()[1])
        finally:
            proc.terminate()
            out, errors = proc.communicate()
    if errors:
        raise SystemExit('Interrupted sample. ' + errors.decode(errors='replace').strip())
    print(f'{(end-start)/1e9:.2f} s, {(done-cpu)/1e9:.4f} CPU s, '
          f'{100*(done-cpu)/(end-start):.3f}% of one core')
    print(f"{memory['Rss']} KiB RSS, {memory['Private_Clean']+memory['Private_Dirty']} KiB private, "
          f"{out.splitlines().count(b'press')} presses")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path, nargs='?', default=Path('wifi-button'))
    parser.add_argument('--interface', default='wlan0')
    parser.add_argument('--mode', choices=['classic', 'ai'], default='classic')
    parser.add_argument('--model', type=Path)
    parser.add_argument('--sensitivity', type=float, default=1)
    parser.add_argument('--seconds', default=90, type=int)
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error('Choose a positive duration.')
    if args.model and args.mode != 'ai':
        parser.error('--model requires --mode ai')
    measure(args.binary.resolve(strict=True), args.interface, args.seconds,
            args.mode, args.model, args.sensitivity)
