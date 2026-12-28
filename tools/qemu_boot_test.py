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
  --test ethernet  replaces the USB keyboard by the board's Ethernet chip
                   (pi_ethernet_usbredir.py), gets an address over DHCP and pings

--ethernet names the chip; with the desktop test it shares a hub with the
keyboard and the mouse, which must keep working while it is polled.

It says nothing about what neither models: high-speed hubs with split
transactions, the radios, PWM audio, V3D, real SD card timing or how fast the board draws.

Usage: qemu_boot_test.py --image IMG --uboot u-boot.bin --dtb BOARD.dtb
"""
import argparse
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from pi_ethernet_usbredir import CHIPS, PiEthernet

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
        if args.ethernet:
            # As on the board, everything hangs off one hub. QEMU's is full
            # speed, so the chip is too, except where a test wants it alone.
            alone = args.test == "ethernet"
            self.lan = PiEthernet(os.path.join(tmp, "lan"), args.ethernet,
                                  "high" if alone else "full")
            command += ["-chardev", f"socket,id=lan,path={tmp}/lan"]
            if alone:
                command += ["-device", "usb-redir,chardev=lan,port=1"]
            else:
                command += ["-device", "usb-hub,port=1", "-device", "usb-redir,chardev=lan,port=1.1",
                            "-device", "usb-kbd,port=1.2", "-device", "usb-mouse,port=1.3"]
        elif not args.no_usb:
            command += ["-device", "usb-kbd", "-device", "usb-mouse"]
            if args.test == "boot":
                stick = os.path.join(tmp, "stick.img")
                with open(stick, "wb") as file:
                    file.write(os.urandom(STICK_SIZE))
                command += ["-drive", f"if=none,id=stick,file={stick},format=raw",
                            "-device", "usb-storage,drive=stick"]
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

STICK_SIZE = 4 << 20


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


    if not args.no_usb:
        # The stick holds random bytes, so there is no volume to mount: read it whole.
        digest = subprocess.run(["cksum", os.path.join(guest.tmp, "stick.img")],
                                check=True, capture_output=True).stdout.split()[0]
        guest.run("USB stick", "sudo dd if=/dev/rdisk1 bs=65536 2>/dev/null | cksum",
                  re.compile(rb"\n" + digest + rb"\s"), 240)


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
            guest.key({" ": "spc", "\n": "ret", "/": "slash", ".": "dot", "-": "minus"}.get(char, char))

    def settle(what, name, before=None):
        """Wait for a picture that is not black, not `before`, and stays put."""
        start = time.monotonic()
        last = None
        while time.monotonic() - start < args.timeout:
            sample = guest.screen()[2][::3001]
            if (sum(sample) / len(sample) > 30 and last is not None
                    and differing(sample, last) < 0.01
                    and (before is None or differing(sample, before) > 0.05)):
                print(f"ok   {what} ({time.monotonic() - start:.0f}s)", flush=True)
                shot(name)
                return sample
            last = sample
            guest.idle(5)
        shot(f"no-{name}")
        raise Failure(f"{what}: not drawn in {args.timeout}s")

    def differing(one, other):
        return sum(abs(a - b) > 8 for a, b in zip(one, other)) / len(one)

    boot_to_shell(guest, args.timeout)
    # The text console is black; the login window and the desktop are not.
    login = settle("login window", "login")
    # On the first boot it asks for the new password twice.
    type_usb("pure\n")
    guest.idle(8)
    type_usb("pure\n")
    settle("desktop", "desktop", login)
    # The session is still starting, so allow the first reports to go unseen.
    before = guest.screen()[2]
    for attempt in range(12):
        for _ in range(30):
            guest.move(-15 if attempt % 2 == 0 else 15, -8 if attempt % 2 == 0 else 8)
        guest.idle(5)
        changed = sum(a != b for a, b in zip(before, shot("mouse")))
        if changed >= 100:
            break
    else:
        raise Failure(f"USB mouse: only {changed} bytes of the screen changed")
    print("ok   USB mouse moves the pointer", flush=True)
    # Typed on the USB keyboard into Terminal, checked on the serial console.
    type_usb("touch /tmp/argon.t\n")
    guest.idle(10)
    shot("terminal")
    guest.run("USB keyboard reaches Terminal", "ls -l /tmp/argon.t",
              re.compile(rb"\n-rw\S+ .*/tmp/argon\.t"))
    guest.run("compositor", "ps ax", b"loginwindow")
    guest.run("sound server", "ps ax", b"coreaudiod")
    if b"BCM2837PWMAudio: engine ready" not in guest.log:
        raise Failure("the headphone jack's driver did not start")
    if guest.lan:
        guest.run("DHCP address on en0", "ifconfig en0", b"inet 192.168.7.2 ", args.timeout)
        type_usb("ping -c 5 192.168.7.1\n")
        type_usb("touch /tmp/both.t\n")
        guest.idle(15)
        shot("network")
        guest.run("keyboard while the network runs", "ls -l /tmp/both.t",
                  re.compile(rb"\n-rw\S+ .*/tmp/both\.t"))
        print(f"     chip: {guest.lan.counts}", flush=True)
        if guest.lan.errors or not guest.lan.counts["ping"]:
            raise Failure(f"{args.ethernet}: {guest.lan.errors[:5] or 'no ping arrived'}")


def test_ethernet(guest, args):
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
        raise Failure(f"{args.ethernet}: {guest.lan.errors[:5]}")
    if not guest.lan.counts["zlp"]:
        raise Failure(f"{args.ethernet}: no zero-length packet after a 512-byte transfer")


TESTS = {"boot": test_boot, "desktop": test_desktop, "ethernet": test_ethernet}


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--image", required=True)
    parser.add_argument("--uboot", required=True)
    parser.add_argument("--dtb", required=True)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--log", default="qemu-boot.log")
    parser.add_argument("--timeout", type=int, default=240, help="seconds for each boot step")
    parser.add_argument("--test", choices=TESTS, default="boot")
    parser.add_argument("--ethernet", choices=CHIPS, help="put this chip on the USB bus")
    parser.add_argument("--screenshots", help="directory for the desktop test's PPM files")
    parser.add_argument("--no-usb", action="store_true")
    args = parser.parse_args()
    if args.test == "ethernet" and not args.ethernet:
        parser.error("--test ethernet needs --ethernet")

    with tempfile.TemporaryDirectory() as tmp:
        # The image is an artifact and the guest writes to its card, so use a
        # copy. raspi3b wants a power-of-two size, and SDHOST an SDHC card.
        card = os.path.join(tmp, "card.img")
        subprocess.run(["cp", "--sparse=always", args.image, card], check=True)
        os.chmod(card, 0o644)
        os.truncate(card, 4 << 30)
        # QEMU maps no PWM block: tell the audio driver to keep it in RAM.
        dtb = os.path.join(tmp, "board.dtb")
        shutil.copy(args.dtb, dtb)
        subprocess.run(["fdtput", "-t", "x", dtb, "/soc/pwm@7e20c000", "sim-only", "1"], check=True)
        args.dtb = dtb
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
