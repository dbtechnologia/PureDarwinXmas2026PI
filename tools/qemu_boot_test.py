#!/usr/bin/env python3
# Copyright (c) 2026 dbtechnologia. SPDX-License-Identifier: NOASSERTION
"""Boot the built Raspberry Pi image in QEMU's raspi3b and use it.

U-Boot, the EFI loader, the kernel collection and the root filesystem are the
ones in the image. The firmware is not: QEMU's -kernel stands in for
start.elf, so U-Boot and the board's DTB are passed on the command line.

The test logs in on the mini-UART, checks the four CPUs, writes a file,
reboots through the watchdog and reads the file back. It says nothing about
what raspi3b does not model: LAN9514/LAN7515, the radios, PWM audio, V3D, or
real SD card timing.

Usage: qemu_boot_test.py --image IMG --uboot u-boot.bin --dtb BOARD.dtb
"""
import argparse
import os
import re
import socket
import subprocess
import sys
import tempfile
import time

ANSI = re.compile(rb"\x1b\[[0-9;?]*[a-zA-Z]")
PROMPT = b"\x1b[?2004h"  # zsh turns bracketed paste on each time it reads a line
FATAL = (b"panic(cpu", b"Debugger synchronization timed out")


class Guest:
    def __init__(self, args, card, tmp):
        self.log = b""
        self.mark = 0
        path = os.path.join(tmp, "uart1")
        command = [
            args.qemu, "-M", "raspi3b", "-display", "none", "-monitor", "none",
            "-kernel", args.uboot, "-dtb", args.dtb,
            "-drive", f"file={card},if=sd,format=raw",
            # serial0 is the PL011 (U-Boot here), serial1 the mini-UART (XNU).
            "-serial", f"file:{args.log}.pl011",
            "-serial", f"unix:{path},server=on,wait=on",
        ]
        if not args.no_usb:
            command += ["-device", "usb-kbd"]
        self.process = subprocess.Popen(command)
        self.uart = socket.socket(socket.AF_UNIX)
        deadline = time.monotonic() + 20
        while True:
            try:
                self.uart.connect(path)
                break
            except OSError:
                if self.process.poll() is not None or time.monotonic() > deadline:
                    raise SystemExit("FAIL: QEMU did not start")
                time.sleep(0.1)
        self.uart.settimeout(0.5)

    def read(self):
        try:
            data = self.uart.recv(65536)
        except socket.timeout:
            return
        if not data:
            raise Failure("QEMU closed the console")
        self.log += data

    def wait(self, what, needle, timeout):
        """Wait for needle after the last match; needle is bytes or a regex."""
        pattern = needle if isinstance(needle, re.Pattern) else re.compile(re.escape(needle))
        start = time.monotonic()
        while True:
            match = pattern.search(self.log, self.mark)
            for bad in FATAL:
                at = self.log.find(bad, self.mark)
                if at >= 0 and (match is None or at < match.start()):
                    raise Failure(f"{what}: {self.log[at:at + 160].decode('latin1')!r}")
            if match:
                self.mark = match.end()
                print(f"ok   {what} ({time.monotonic() - start:.0f}s)", flush=True)
                return match
            if time.monotonic() - start > timeout:
                raise Failure(f"{what}: not seen in {timeout}s")
            self.read()

    def type(self, line):
        # One byte at a time: XNU polls the mini-UART's 8-byte FIFO every 16 ms.
        for byte in line.encode() + b"\r":
            self.uart.sendall(bytes([byte]))
            time.sleep(0.03)

    def run(self, what, command, expect, timeout=60):
        self.type(command)
        match = self.wait(what, expect, timeout)
        self.wait(f"{what}: prompt", PROMPT, timeout)
        return match


class Failure(Exception):
    pass


def boot_to_shell(guest, timeout):
    guest.wait("XNU 12377 banner", re.compile(rb"Darwin Kernel Version 25\.\S+.*BCM2837"), timeout)
    guest.wait("SDHOST card", b"BCM2837SDHost: card ready", timeout)
    guest.wait("ext4 root", re.compile(rb"BSD root: disk0s2"), timeout)
    guest.wait("launchd", b"has started up", timeout)
    guest.wait("console login", b"(console)", timeout)
    time.sleep(3)
    guest.type("")
    guest.wait("shell prompt", PROMPT, timeout)


def test(guest, timeout):
    boot_to_shell(guest, timeout)
    # The typed line is echoed, so every expected string is one only the output has.
    guest.run("arm64 userland", "uname -m", re.compile(rb"\narm64\r*\n"))
    guest.run("four CPUs", "sysctl hw.ncpu", b"hw.ncpu: 4")
    guest.run("configd", "ps ax", b"/usr/libexec/configd")
    written = guest.run("write to the card",
                        "dd if=/dev/urandom of=/qemu.t bs=65536 count=16; sync; cksum /qemu.t",
                        re.compile(rb"\n(\d+) 1048576 /qemu\.t"), 120).group(1)
    guest.type("reboot")
    guest.wait("reboot requested", b"MACH Reboot", 90)
    boot_to_shell(guest, timeout)
    read = guest.run("read back after the reboot", "cksum /qemu.t",
                     re.compile(rb"\n(\d+) 1048576 /qemu\.t"), 120).group(1)
    if read != written:
        raise Failure(f"checksum changed over the reboot: {written!r} -> {read!r}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--image", required=True)
    parser.add_argument("--uboot", required=True)
    parser.add_argument("--dtb", required=True)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--log", default="qemu-boot.log")
    parser.add_argument("--timeout", type=int, default=240, help="seconds for each boot step")
    parser.add_argument("--no-usb", action="store_true")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        # The image is an artifact and the guest writes to its card, so use a
        # copy. raspi3b wants a power-of-two size, and SDHOST an SDHC card.
        card = os.path.join(tmp, "card.img")
        subprocess.run(["cp", "--sparse=always", args.image, card], check=True)
        os.chmod(card, 0o644)
        os.truncate(card, 4 << 30)
        guest = Guest(args, card, tmp)
        try:
            test(guest, args.timeout)
        except Failure as failure:
            print(f"FAIL {failure}")
            print(ANSI.sub(b"", guest.log[-4000:]).decode("latin1"))
            return 1
        finally:
            guest.process.kill()
            guest.process.wait()
            with open(args.log, "wb") as log:
                log.write(guest.log)
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
