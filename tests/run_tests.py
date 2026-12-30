#!/usr/bin/env python3

# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Vladlen Popolitov


"""Exercise the local FreeBSD SOF PCM driver."""

import argparse
import array
import errno
import fcntl
import math
import os
import platform
import random
import re
import shutil
import signal
import subprocess
import sys
import threading
import time

DSP = "/dev/dsp0"
MIXER = "/dev/mixer0"
SNDSTAT = "/dev/sndstat"
AFMT_S32_LE = 0x00001000
SNDCTL_DSP_RESET = 0x20005000
SNDCTL_DSP_SPEED = 0xC0045002
SNDCTL_DSP_SETFMT = 0xC0045005
SNDCTL_DSP_CHANNELS = 0xC0045006
RATE = 48000
FRAME_BYTES = 8
KERNEL_ERRORS = re.compile(
    r"witness|lock order|panic|IPC3 cmd=.*rejected|PPLC RUN.*(?:timed out|failed)|stale poll|failed",
    re.IGNORECASE,
)
UNIT = 0


def configure(fd):
    for request, expected, label in (
        (SNDCTL_DSP_SETFMT, AFMT_S32_LE, "format"),
        (SNDCTL_DSP_CHANNELS, 2, "channels"),
        (SNDCTL_DSP_SPEED, 48000, "rate"),
    ):
        value = array.array("i", [expected])
        fcntl.ioctl(fd, request, value, True)
        if value[0] != expected:
            raise RuntimeError(f"OSS {label}: requested {expected}, got {value[0]}")


def preflight():
    discover_sof_devices()
    if platform.system() != "FreeBSD":
        raise RuntimeError("This suite requires FreeBSD")
    for path in (DSP, MIXER, SNDSTAT):
        if not os.path.exists(path):
            raise RuntimeError(f"Missing {path}")
    for program in ("mixer", "dmesg", "vmstat", "sysctl"):
        if shutil.which(program) is None:
            raise RuntimeError(f"Missing command: {program}")
    users = subprocess.run(["fstat", DSP], text=True, capture_output=True, timeout=10)
    if users.returncode == 0 and len(users.stdout.splitlines()) > 1:
        raise RuntimeError(f"{DSP} is already in use: {users.stdout.strip()}")
    with open(SNDSTAT, encoding="utf-8") as status:
        lines = status.read().splitlines()
    if not any(("Intel SOF Audio" in line or "Intel Tiger Lake-LP SOF Audio Controller" in line) and
               (("(1p:" in line and "1r:" in line) or "(play/rec)" in line)
               for line in lines):
        raise RuntimeError("SOF playback and capture not found in /dev/sndstat")
    run_worker("negotiate", 30)
    print("PASS device preflight and S32 OSS negotiation", flush=True)


def command(args, timeout=15):
    return subprocess.run(args, check=True, text=True, capture_output=True,
                          timeout=timeout).stdout


def set_mixer(control, value):
    output = command(["mixer", "-f", MIXER, f"{control}={value:.2f}"])
    if control == "vol" and ("Device not configured" in output or "unavailable" in output):
        return
    match = re.search(rf"\b{re.escape(control)}\s*=\s*([0-9.]+):([0-9.]+)", output)
    if control == "vol" and (not match or any(abs(float(part) - value) > 0.02 for part in match.groups())):
        return
    match = re.search(rf"\b{re.escape(control)}\s*=\s*([0-9.]+):([0-9.]+)", output)
    if not match or any(abs(float(part) - value) > 0.02 for part in match.groups()):
        raise RuntimeError(f"mixer {control} readback did not match {value}: {output.strip()}")


def mixer_smoke():
    set_mixer("vol", 0.25)
    before_mute = kernel_log()
    set_mixer("vol", 0.0)
    debug_level = int(command(["sysctl", "-n", "hw.snd_intel_sof.debug"]).strip())
    if debug_level >= 2:
        rows = new_kernel_lines(before_mute, kernel_log())
        for channel in (0, 1):
            marker = f"speaker pin amp channel={channel} readback=0x80"
            if not any(marker in line for line in rows):
                raise RuntimeError(f"missing hardware mute readback: {marker}")
        print("PASS speaker pin mute readback 0x80", flush=True)
        headphone = [re.search(r"headphone pin amp channel=\d+ readback=0x([0-9a-fA-F]+)", line)
                     for line in rows]
        headphone = [match for match in headphone if match is not None]
        if headphone:
            if any((int(match.group(1), 16) & 0x80) == 0 for match in headphone):
                raise RuntimeError("headphone pin amp was not muted at zero volume")
            print("PASS headphone pin mute readback", flush=True)
        else:
            print("SKIP headphone pin amp readback unavailable", flush=True)
    else:
        print("SKIP speaker pin mute readback (hw.snd_intel_sof.debug < 2)", flush=True)
    set_mixer("vol", 0.75)
    print("PASS mixer volume readback", flush=True)


def capture_mute_worker(control):
    if control != "current":
        set_mixer(control, 0.0)
    fd = open_dsp(os.O_RDONLY)
    try:
        configure(fd)
        captured = bytearray()
        while len(captured) < 2 * RATE * FRAME_BYTES:
            chunk = os.read(fd, min(8192, 2 * RATE * FRAME_BYTES - len(captured)))
            if not chunk:
                raise RuntimeError("muted capture returned EOF")
            captured.extend(chunk)
    finally:
        close_dsp(fd)
    samples = array.array("i")
    samples.frombytes(captured[RATE * FRAME_BYTES:])
    if sys.byteorder != "little":
        samples.byteswap()
    rms = math.sqrt(sum((sample / 2147483648.0) ** 2 for sample in samples) /
                    len(samples))
    if rms > 0.000001:
        raise RuntimeError(f"{control} muted capture RMS={rms:.9f}")
    print(f"PASS {control} muted capture RMS={rms:.9f}", flush=True)


def run_capture_mute(control):
    result = isolated_process([sys.executable, os.path.abspath(__file__),
                               "--worker-mute", control], 30)
    if result.stdout:
        print(result.stdout, end="", flush=True)
    if result.returncode:
        raise RuntimeError(f"mute worker failed ({result.returncode}): {result.stderr.strip()}")


def tone(seconds):
    data = array.array("i")
    for frame in range(int(RATE * seconds)):
        sample = int(0.2 * 2147483647 * math.sin(2 * math.pi * 440 * frame / RATE))
        data.extend((sample, sample))
    if sys.byteorder != "little":
        data.byteswap()
    return data.tobytes()


def write_all(fd, data):
    remaining = memoryview(data)
    while remaining:
        written = os.write(fd, remaining)
        if written <= 0:
            raise RuntimeError("playback write made no progress")
        remaining = remaining[written:]


def duplex_worker(seconds):
    expected_bytes = int(RATE * seconds) * FRAME_BYTES
    audio = tone(seconds)
    ready = threading.Event()
    failures = []
    captured = bytearray()

    def capture():
        try:
            fd = open_dsp(os.O_RDONLY)
            try:
                configure(fd)
                ready.set()
                while len(captured) < expected_bytes:
                    chunk = os.read(fd, min(8192, expected_bytes - len(captured)))
                    if not chunk:
                        raise RuntimeError("capture returned EOF")
                    captured.extend(chunk)
            finally:
                close_dsp(fd)
        except Exception as error:
            failures.append(error)
            ready.set()

    reader = threading.Thread(target=capture, daemon=True)
    reader.start()
    if not ready.wait(10) or failures:
        raise RuntimeError(f"capture setup failed: {failures}")
    fd = open_dsp(os.O_WRONLY)
    start = time.monotonic()
    try:
        configure(fd)
        write_all(fd, audio)
    finally:
        close_dsp(fd)
    elapsed = time.monotonic() - start
    reader.join(10)
    if reader.is_alive() or failures:
        raise RuntimeError(f"capture did not finish: {failures}")
    values = array.array("i")
    values.frombytes(captured)
    if sys.byteorder != "little":
        values.byteswap()
    rms = math.sqrt(sum((sample / 2147483648.0) ** 2 for sample in values) / len(values))
    lower, upper = ((1.8, 3.0) if seconds == 2 else (0.8, 2.0))
    if len(captured) != expected_bytes or rms <= 0.00005:
        raise RuntimeError(f"capture bytes={len(captured)} RMS={rms:.8f}")
    if not lower <= elapsed <= upper:
        raise RuntimeError(f"playback duration {elapsed:.3f}s outside {lower}-{upper}s")
    print(f"PASS duplex {seconds}s: playback={elapsed:.3f}s capture={len(captured)} bytes RMS={rms:.8f}", flush=True)


def run_duplex(seconds):
    result = isolated_process([sys.executable, os.path.abspath(__file__),
                               "--worker-duplex", str(seconds)], 30)
    if result.stdout:
        print(result.stdout, end="", flush=True)
    if result.returncode:
        raise RuntimeError(f"duplex worker failed ({result.returncode}): {result.stderr.strip()}")


def kernel_log():
    return command(["dmesg"]).splitlines()


def new_kernel_lines(before, after):
    if not before:
        return after
    anchor = before[-min(32, len(before)):]
    for end in range(len(after), len(anchor) - 1, -1):
        if after[end - len(anchor):end] == anchor:
            return after[end:]
    raise RuntimeError("dmesg wrapped or changed; cannot isolate new kernel messages")


class KernelMonitor:
    def __init__(self, initial):
        self.previous = initial
        self.stop_event = threading.Event()
        self.errors = []
        self.count = 0
        self.thread = threading.Thread(target=self._run, daemon=True)

    def _sample(self):
        current = kernel_log()
        lines = new_kernel_lines(self.previous, current)
        self.count += len(lines)
        self.errors.extend(line for line in lines
                           if KERNEL_ERRORS.search(line) and
                           not ("GET_PARAMETER vendor failed" in line and "continuing" in line))
        self.previous = current

    def _run(self):
        try:
            while not self.stop_event.wait(0.1):
                self._sample()
            self._sample()
        except Exception as error:
            self.errors.append(f"kernel monitor failed: {error}")

    def start(self):
        self.thread.start()

    def finish(self):
        self.stop_event.set()
        self.thread.join(20)
        if self.thread.is_alive():
            raise RuntimeError("kernel monitor did not stop")
        if self.errors:
            raise RuntimeError("new kernel error lines:\n" + "\n".join(self.errors[-20:]))


def devbuf():
    for line in command(["vmstat", "-m"]).splitlines():
        fields = line.split()
        if fields and fields[0] == "devbuf" and len(fields) >= 4:
            return int(fields[1]), int(fields[2]), int(fields[3])
    raise RuntimeError("vmstat -m did not report devbuf")


def cycles_worker():
    block = tone(1)[:8192]
    randomizer = random.Random()
    for direction in (os.O_WRONLY, os.O_RDONLY):
        for index in range(25):
            fd = open_dsp(direction)
            try:
                configure(fd)
                if direction == os.O_WRONLY:
                    write_all(fd, block)
                else:
                    count = 0
                    while count < 8192:
                        chunk = os.read(fd, 8192 - count)
                        if not chunk:
                            raise RuntimeError("capture returned EOF during cycle")
                        count += len(chunk)
                time.sleep(randomizer.uniform(0.003, 0.007))
                if index % 2 == 0:
                    fcntl.ioctl(fd, SNDCTL_DSP_RESET)
            finally:
                close_dsp(fd)
        label = "playback" if direction == os.O_WRONLY else "capture"
        print(f"PASS {label}: 25 alternating reset/close cycles", flush=True)


def negotiate_worker():
    for mode in (os.O_WRONLY, os.O_RDONLY):
        fd = open_dsp(mode)
        try:
            configure(fd)
        finally:
            close_dsp(fd)


def thrash_worker():
    stop = threading.Event()
    ready = threading.Event()
    failures = []

    def capture():
        try:
            fd = open_dsp(os.O_RDONLY)
            try:
                configure(fd)
                ready.set()
                while not stop.is_set():
                    if not os.read(fd, 8192):
                        raise RuntimeError("stress capture returned EOF")
            finally:
                close_dsp(fd)
        except Exception as error:
            failures.append(error)
            ready.set()

    reader = threading.Thread(target=capture, daemon=True)
    reader.start()
    if not ready.wait(10) or failures:
        raise RuntimeError(f"stress capture setup failed: {failures}")
    audio = tone(0.2)
    try:
        for index in range(15):
            mixer_errors = []

            def change_volume():
                try:
                    for level in (0.20, 0.60, 0.00, 0.75):
                        set_mixer("vol", level)
                        set_mixer("mic", level)
                        set_mixer("rec", level)
                except Exception as error:
                    mixer_errors.append(error)

            mixer_thread = threading.Thread(target=change_volume, daemon=True)
            mixer_thread.start()
            fd = open_dsp(os.O_WRONLY)
            try:
                configure(fd)
                write_all(fd, audio)
            finally:
                close_dsp(fd)
            mixer_thread.join(20)
            if mixer_thread.is_alive() or mixer_errors or failures:
                raise RuntimeError(f"stress iteration {index + 1}: mixer={mixer_errors}, capture={failures}")
        print("PASS 15 duplex playback/mixer iterations", flush=True)
    finally:
        stop.set()
        reader.join(10)
    if reader.is_alive() or failures:
        raise RuntimeError(f"stress capture did not stop cleanly: {failures}")


def open_dsp(mode):
    deadline = time.monotonic() + 0.100
    while True:
        try:
            return os.open(DSP, mode)
        except OSError as error:
            if error.errno != errno.EBUSY or time.monotonic() >= deadline:
                raise
            time.sleep(0.005)


def close_dsp(fd):
    os.close(fd)
    time.sleep(0.005)


def isolated_process(args, timeout):
    process = subprocess.Popen(args, text=True, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, start_new_session=True)
    try:
        stdout, stderr = process.communicate(timeout=timeout)
    except BaseException:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        process.communicate()
        raise
    return subprocess.CompletedProcess(args, process.returncode, stdout, stderr)


def run_worker(name, timeout):
    result = isolated_process([sys.executable, os.path.abspath(__file__),
                               f"--worker-{name}"], timeout)
    if result.stdout:
        print(result.stdout, end="", flush=True)
    if result.returncode:
        raise RuntimeError(f"{name} worker failed ({result.returncode}): {result.stderr.strip()}")


def device_suspend():
    if shutil.which("devctl") is None:
        print("SKIP device suspend: devctl unavailable", flush=True)
        return
    prefix = [] if os.geteuid() == 0 else ["sudo", "-n"]
    if prefix and (shutil.which("sudo") is None or subprocess.run(
            prefix + ["true"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            timeout=10).returncode != 0):
        print("SKIP device suspend: non-interactive sudo unavailable", flush=True)
        return
    suspended = False
    try:
        set_mixer("mic", 0.0)
        suspended = True
        command(prefix + ["devctl", "suspend", f"pcm{UNIT}"], timeout=30)
        command(prefix + ["devctl", "resume", f"pcm{UNIT}"], timeout=30)
        suspended = False
        run_capture_mute("current")
    finally:
        if suspended:
            command(prefix + ["devctl", "resume", f"pcm{UNIT}"], timeout=30)
        set_mixer("mic", 0.75)
    run_duplex(1)
    print("PASS device-only suspend/resume and post-resume duplex", flush=True)


def health_check(monitor, before_memory):
    monitor.finish()
    after_memory = devbuf()
    count_change = after_memory[0] - before_memory[0]
    bytes_change = after_memory[1] - before_memory[1]
    count_limit = max(128, before_memory[0] // 10)
    bytes_limit = max(1024 * 1024, before_memory[1] // 10)
    print(f"devbuf delta: allocations={count_change:+d}, bytes={bytes_change:+d} "
          f"(limits: +{count_limit}, +{bytes_limit})", flush=True)
    if count_change > count_limit or bytes_change > bytes_limit:
        raise RuntimeError("devbuf growth exceeded threshold; repeat runs to assess leaks")
    print(f"PASS kernel health ({monitor.count} new log lines; no monitored errors)", flush=True)


def terminate_signal(signum, frame):
    raise KeyboardInterrupt(f"signal {signum}")


def discover_sof_devices():
    global DSP, MIXER, UNIT
    if not os.path.exists(SNDSTAT):
        return
    with open(SNDSTAT, encoding="utf-8") as status:
        lines = status.read().splitlines()
    for line in lines:
        match = re.match(r"\s*pcm(\d+):.*SOF Audio Controller", line)
        if match is not None:
            UNIT = int(match.group(1))
            DSP = f"/dev/dsp{UNIT}"
            MIXER = f"/dev/mixer{UNIT}"
            return


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("smoke", "stress"), default="smoke")
    parser.add_argument("--with-devctl-suspend", action="store_true")
    parser.add_argument("--worker-duplex", type=int, choices=(1, 2), help=argparse.SUPPRESS)
    parser.add_argument("--worker-negotiate", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--worker-cycles", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--worker-thrash", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--worker-mute", choices=("mic", "rec", "current"),
                        help=argparse.SUPPRESS)
    args = parser.parse_args()
    discover_sof_devices()

    worker = (args.worker_duplex or args.worker_negotiate or args.worker_cycles or
              args.worker_thrash or args.worker_mute)
    if worker:
        try:
            if args.worker_duplex:
                duplex_worker(args.worker_duplex)
            elif args.worker_negotiate:
                negotiate_worker()
            elif args.worker_cycles:
                cycles_worker()
            elif args.worker_mute:
                capture_mute_worker(args.worker_mute)
            else:
                thrash_worker()
        except Exception as error:
            print(f"FAIL: {error}", file=sys.stderr, flush=True)
            return 1
        return 0

    signal.signal(signal.SIGTERM, terminate_signal)
    monitor = None
    before_memory = None
    restore = False
    failed = False
    try:
        monitor = KernelMonitor(kernel_log())
        before_memory = devbuf()
        monitor.start()
        preflight()
        restore = True
        mixer_smoke()
        for control in ("mic", "rec"):
            run_capture_mute(control)
        set_mixer("mic", 0.75)
        run_duplex(2)
        if args.mode == "stress":
            run_worker("cycles", 180)
            run_worker("thrash", 180)
            if args.with_devctl_suspend:
                device_suspend()
            run_duplex(2)
    except (Exception, KeyboardInterrupt) as error:
        print(f"FAIL: {error}", file=sys.stderr, flush=True)
        failed = True
    finally:
        if restore:
            for control in ("vol", "pcm", "mic", "rec"):
                try:
                    set_mixer(control, 0.75)
                except (OSError, RuntimeError, subprocess.SubprocessError) as error:
                    print(f"FAIL mixer restore {control}: {error}", file=sys.stderr, flush=True)
                    failed = True
        if monitor is not None and before_memory is not None:
            try:
                health_check(monitor, before_memory)
            except (OSError, RuntimeError, subprocess.SubprocessError) as error:
                print(f"FAIL kernel health: {error}", file=sys.stderr, flush=True)
                failed = True
    if not failed:
        print(f"PASS {args.mode} suite", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())