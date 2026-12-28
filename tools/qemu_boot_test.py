#!/usr/bin/env python3
# Copyright (c) 2026 dbtechnologia. SPDX-License-Identifier: NOASSERTION
"""Boot the built Raspberry Pi image in QEMU's raspi3b and use it.

U-Boot, the EFI loader, the kernel collection and the root filesystem are the
ones in the image. The firmware is not: QEMU's -kernel stands in for
start.elf, so U-Boot and the board's DTB are passed on the command line.

The test logs in on the mini-UART, checks the four CPUs, writes a file,
reboots through the watchdog and reads the file back. Two more modes:

  --test desktop   waits for Argon on the 1920x1080 framebuffer, then moves the
                   USB mouse and types in Terminal, and saves screenshots
  --test lan7800   replaces the USB keyboard by an emulated LAN7800
                   (lan7800_usbredir.py), gets an address over DHCP and pings

It says nothing about what neither models: LAN9514, the LAN7515's hub, the
radios, PWM audio, V3D, real SD card timing or how fast the board draws.

Usage: qemu_boot_test.py --image IMG --uboot u-boot.bin --dtb BOARD.dtb
"""
import argparse
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
import time

from lan7800_usbredir import Lan7800

ANSI = re.compile(rb"\x1b\[[0-9;?]*[a-zA-Z]")
PROMPT = b"\x1b[?2004h"  # zsh turns bracketed paste on each time it reads a line
FATAL = (b"panic(cpu", b"Debugger synchronization timed out")


class Guest:
    def __init__(self, args, card, tmp):
        self.log = b""
        self.mark = 0
        path = os.path.join(tmp, "uart1")
        command = [
            args.qemu, "-M", "raspi3b", "-display", "none",
            "-qmp", f"unix:{tmp}/qmp,server=on,wait=off",
            "-global", "bcm2835-fb.xres=1920", "-global", "bcm2835-fb.yres=1080",
            "-kernel", args.uboot, "-dtb", args.dtb,
            "-drive", f"file={card},if=sd,format=raw",
            # serial0 is the PL011 (U-Boot here), serial1 the mini-UART (XNU).
            "-serial", f"file:{args.log}.pl011",
            "-serial", f"unix:{path},server=on,wait=on",
        ]
        self.tmp = tmp
        self.lan = None
        if args.test == "lan7800":
            # port=1: QEMU's own hub is full speed and this chip is not
            self.lan = Lan7800(os.path.join(tmp, "lan"))
            command += ["-chardev", f"socket,id=lan,path={tmp}/lan",
                        "-device", "usb-redir,chardev=lan,port=1"]
        elif not args.no_usb:
            command += ["-device", "usb-kbd", "-device", "usb-mouse"]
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
        self.qmp = socket.socket(socket.AF_UNIX)
        self.qmp.connect(os.path.join(tmp, "qmp"))
        self.qmp_file = self.qmp.makefile("rw")
        self.qmp_file.readline()
        self.monitor("qmp_capabilities")

    def monitor(self, command, **arguments):
        self.qmp_file.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
        self.qmp_file.flush()
        while True:
            answer = json.loads(self.qmp_file.readline())
            if "error" in answer:
                raise Failure(f"{command}: {answer['error']}")
            if "return" in answer:
                return answer["return"]

    def key(self, *names):
        keys = [{"type": "qcode", "data": name} for name in names]
        self.monitor("send-key", keys=keys)
        time.sleep(0.4)

    def move(self, dx, dy):
        self.monitor("input-send-event", events=[
            {"type": "rel", "data": {"axis": "x", "value": dx}},
            {"type": "rel", "data": {"axis": "y", "value": dy}}])
        time.sleep(0.05)

    def idle(self, seconds):
        """Let the guest run, keeping its console drained."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.read()

    def screen(self):
        """The framebuffer as (width, height, RGB bytes)."""
        path = os.path.join(self.tmp, "screen.ppm")
        self.monitor("screendump", filename=path)
        with open(path, "rb") as file:
            data = file.read()
        head = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
        return int(head.group(1)), int(head.group(2)), data[head.end():]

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


def test_boot(guest, args):
    timeout = args.timeout
    boot_to_shell(guest, timeout)
    # The typed line is echoed, so every expected string is one only the output has.
    guest.run("arm64 userland", "uname -m", re.compile(rb"\narm64\r*\n"))
    guest.run("four CPUs", "sysctl hw.ncpu", b"hw.ncpu: 4")
    guest.run("configd", "ps ax", b"(configd)")
    written = guest.run("write to the card",
                        "dd if=/dev/urandom of=$HOME/qemu.t bs=65536 count=16; sync; cksum <$HOME/qemu.t",
                        re.compile(rb"\n(\d+) 1048576\s"), 120).group(1)
    guest.type("sudo reboot")
    guest.wait("reboot requested", b"MACH Reboot", 90)
    boot_to_shell(guest, timeout)
    read = guest.run("read back after the reboot", "cksum <$HOME/qemu.t",
                     re.compile(rb"\n(\d+) 1048576\s"), 120).group(1)
    if read != written:
        raise Failure(f"checksum changed over the reboot: {written!r} -> {read!r}")


def test_desktop(guest, args):
    def shot(name):
        width, height, pixels = guest.screen()
        if args.screenshots:
            os.makedirs(args.screenshots, exist_ok=True)
            with open(os.path.join(args.screenshots, f"{name}.ppm"), "wb") as file:
                file.write(b"P6 %d %d 255\n" % (width, height) + pixels)
        return pixels

    def type_usb(text):
        for char in text:
            guest.key({" ": "spc", "\n": "ret", "/": "slash", ".": "dot"}.get(char, char))

    boot_to_shell(guest, args.timeout)
    # The text console is black; the login window has a light background.
    start = time.monotonic()
    while True:
        sample = guest.screen()[2][::3001]
        if sum(sample) / len(sample) > 30:
            break
        if time.monotonic() - start > args.timeout:
            shot("no-login-window")
            raise Failure(f"login window: not drawn in {args.timeout}s")
        guest.idle(5)
    print(f"ok   login window ({time.monotonic() - start:.0f}s)", flush=True)
    guest.idle(10)
    shot("login")
    # On the first boot it asks for the new password twice.
    type_usb("pure\n")
    guest.idle(8)
    type_usb("pure\n")
    guest.idle(100)
    before = shot("desktop")
    for _ in range(30):
        guest.move(-15, -8)
    guest.idle(5)
    changed = sum(a != b for a, b in zip(before, shot("mouse")))
    if changed < 100:
        raise Failure(f"USB mouse: only {changed} bytes of the screen changed")
    print("ok   USB mouse moves the pointer", flush=True)
    # Typed on the USB keyboard into Terminal, checked on the serial console.
    type_usb("touch /tmp/argon.t\n")
    guest.idle(10)
    shot("terminal")
    guest.run("USB keyboard reaches Terminal", "ls -l /tmp/argon.t",
              re.compile(rb"\n-rw\S+ .*/tmp/argon\.t"))
    guest.run("compositor", "ps ax", b"loginwindow")


def test_lan7800(guest, args):
    boot_to_shell(guest, args.timeout)
    guest.idle(30)
    guest.run("DHCP address on en0", "ifconfig en0", b"inet 192.168.7.2 ", args.timeout)
    # 1400 bytes span three packets. 462 make a 512-byte transfer, which only
    # ends if the driver sends a zero-length packet.
    for size in (56, 1400, 462):
        guest.run(f"ping, {size} bytes", f"ping -c 3 -s {size} 192.168.7.1",
                  b"3 packets transmitted, 3 packets received")
    print(f"     chip: {guest.lan.counts}", flush=True)
    if guest.lan.errors:
        raise Failure(f"LAN7800: {guest.lan.errors[:5]}")
    if not guest.lan.counts["zlp"]:
        raise Failure("LAN7800: no zero-length packet after a 512-byte transfer")


TESTS = {"boot": test_boot, "desktop": test_desktop, "lan7800": test_lan7800}


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--image", required=True)
    parser.add_argument("--uboot", required=True)
    parser.add_argument("--dtb", required=True)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--log", default="qemu-boot.log")
    parser.add_argument("--timeout", type=int, default=240, help="seconds for each boot step")
    parser.add_argument("--test", choices=TESTS, default="boot")
    parser.add_argument("--screenshots", help="directory for the desktop test's PPM files")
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
            TESTS[args.test](guest, args)
        except Failure as failure:
            print(f"FAIL {failure}")
            if guest.process.poll() is None:
                try:
                    guest.idle(3)  # the rest of a panic message
                except Failure:
                    pass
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
