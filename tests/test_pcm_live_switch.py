#!/usr/bin/env python3

import array
import math
import os
import signal
import subprocess
import time

import run_tests


def timeout(signum, frame):
    raise TimeoutError("capture source switch stalled")


def set_mode(value):
    subprocess.run(["sudo", "-n", "sysctl",
                    f"hw.snd_intel_sof.headset_mic={value}"],
                   check=True, stdout=subprocess.DEVNULL, timeout=10)


def record(fd, label):
    size = run_tests.RATE * run_tests.FRAME_BYTES
    data = bytearray()
    start = time.monotonic()
    while len(data) < size:
        chunk = os.read(fd, min(8192, size - len(data)))
        if not chunk:
            raise RuntimeError(f"{label}: capture returned EOF")
        data.extend(chunk)
    elapsed = time.monotonic() - start
    samples = array.array("i")
    samples.frombytes(data)
    rms = math.sqrt(sum((sample / 2147483648.0) ** 2 for sample in samples) /
                    len(samples))
    if elapsed > 5:
        raise RuntimeError(f"{label}: capture took {elapsed:.3f}s")
    print(f"{label}: bytes={len(data)} elapsed={elapsed:.3f}s RMS={rms:.9f}",
          flush=True)


original = subprocess.check_output(
    ["sysctl", "-n", "hw.snd_intel_sof.headset_mic"], text=True).strip()
signal.signal(signal.SIGALRM, timeout)
fd = None
try:
    set_mode(-1)
    fd = run_tests.open_dsp(os.O_RDONLY)
    run_tests.configure(fd)
    signal.alarm(20)
    record(fd, "headset before switch")
    set_mode(0)
    record(fd, "DMIC after switch")
    set_mode(-1)
    record(fd, "headset after switch")
    print("PASS live PCM capture source switching", flush=True)
finally:
    signal.alarm(0)
    if fd is not None:
        run_tests.close_dsp(fd)
    set_mode(original)