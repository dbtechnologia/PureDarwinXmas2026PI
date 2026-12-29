#!/usr/bin/env python3
# Copyright (c) 2026 dbtechnologia. SPDX-License-Identifier: NOASSERTION
"""Boot the built Raspberry Pi image in QEMU's raspi3b and use it.

U-Boot, the EFI loader, the kernel collection and the root filesystem are the
ones in the image. The firmware is not: QEMU's -kernel stands in for
start.elf, so U-Boot and the board's DTB are passed on the command line.

The test logs in on the mini-UART, checks the four CPUs, writes a file,
reboots through the watchdog and reads the file back. Then it reads a USB
stick, before and after unplugging it, and the report the image leaves on the
card's FAT partition. Two more modes:

  --test desktop   waits for Argon on the 1920x1080 framebuffer, then moves the
                   USB mouse and types in Terminal, unplugs both and does so
                   again, and saves screenshots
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
import queue
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

from pi_ethernet_usbredir import CHIPS, PiEthernet

ANSI = re.compile(rb"\x1b\[[0-9;?]*[a-zA-Z]")
PROMPT = b"\x1b[?2004h"  # zsh turns bracketed paste on each time it reads a line
# The start-up on a small television, 1360 x 768, as the one of the physical tests
SCREENS = {"boot": (1360, 768), "desktop": (1920, 1080), "ethernet": (1920, 1080)}
VIDEO_MEMORY = 128 << 20  # gpu_mem in config.txt: the board's memory map ends at 896 MiB
FRAMEBUFFER = (1 << 30) - VIDEO_MEMORY + (1 << 20)  # bcm2835-fb leaves 1 MiB below
FATAL = (b"panic(cpu", b"Debugger synchronization timed out")


class Guest:
    def __init__(self, args, card, tmp):
        self.log = b""
        self.mark = 0
        self.size = SCREENS[args.test]
        path = os.path.join(tmp, "uart1")
        command = [
            args.qemu, "-M", "raspi3b", "-display", "none",
            "-qmp", f"unix:{tmp}/qmp,server=on,wait=off",
            "-global", f"bcm2835-fb.xres={self.size[0]}", "-global", f"bcm2835-fb.yres={self.size[1]}",
            "-global", f"bcm2835-fb.vcram-size={VIDEO_MEMORY}",
            "-kernel", args.uboot, "-dtb", args.dtb,
            "-drive", f"file={card},if=sd,format=raw",
            # serial0 is the PL011 (U-Boot here), serial1 the mini-UART (XNU).
            "-serial", f"file:{args.log}.pl011",
            "-serial", f"unix:{path},server=on,wait=on",
        ]
        self.tmp = tmp
        self.card = card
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
                            "-device", "usb-kbd,id=kbd,port=1.2", "-device", "usb-mouse,id=mouse,port=1.3"]
        elif not args.no_usb:
            command += ["-device", "usb-kbd", "-device", "usb-mouse"]
            if args.test == "boot":
                stick = os.path.join(tmp, "stick.img")
                with open(stick, "wb") as file:
                    file.write(os.urandom(STICK_SIZE))
                command += ["-drive", f"if=none,id=stick,file={stick},format=raw",
                            "-device", "usb-storage,id=stick0,drive=stick"]
        self.errors = open(args.log + ".qemu", "w+", encoding="utf-8")
        self.process = subprocess.Popen(command, stderr=self.errors)
        self.uart = socket.socket(socket.AF_UNIX)
        deadline = time.monotonic() + 120
        while True:
            try:
                self.uart.connect(path)
                break
            except OSError:
                if self.process.poll() is not None or time.monotonic() > deadline:
                    raise SystemExit("FAIL: QEMU did not start")
                time.sleep(0.1)
        # A thread of its own reads the console all the time. A console nobody reads
        # blocks the virtual CPU that writes to it, and with it every monitor command.
        self.console = queue.Queue()
        threading.Thread(target=self.drain, daemon=True).start()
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

    def faults(self):
        """What the board's processor refuses and stock QEMU lets pass (tools/qemu-strict), and broken USB requests."""
        self.errors.seek(0)
        strict = [line.strip() for line in self.errors if line.startswith("strict:")]
        # A control request that broke off: the Ethernet chip would lose its set-up (defect 32).
        return strict + re.findall(r"read of reg [^\n]*failed[^\n]*", self.log.decode("utf-8", "replace"))

    def unplug(self, *devices):
        for device in devices:
            self.monitor("device_del", id=device)
        for device in devices:
            self.wait(f"{device} unplugged", re.compile(rb"USBController: device \d+ unplugged"), 300)

    def plug(self, driver, device, **options):
        self.monitor("device_add", driver=driver, id=device, **options)
        self.wait(f"{device} plugged in", b"USBController: publishing IOUSBDevice", 300)

    def key(self, *names):
        keys = [{"type": "qcode", "data": name} for name in names]
        self.monitor("send-key", keys=keys)
        time.sleep(0.4)

    def hold(self, name, down):
        self.monitor("input-send-event", events=[
            {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": name}}}])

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
        # Not screendump: with four vCPUs, QEMU 8.2 can deadlock on the dirty
        # bitmap. This is the memory the display controller scans out.
        path = os.path.join(self.tmp, "screen.raw")
        width, height = self.size
        self.monitor("pmemsave", val=FRAMEBUFFER, size=width * height * 4, filename=path)
        with open(path, "rb") as file:
            data = file.read()
        pixels = bytearray(width * height * 3)
        for channel in range(3):  # stored as B, G, R, unused
            pixels[channel::3] = data[2 - channel::4]
        return width, height, bytes(pixels)

    def drain(self):
        while True:
            try:
                data = self.uart.recv(65536)
            except OSError:
                data = b""
            self.console.put(data)
            if not data:
                return

    def read(self):
        try:
            data = self.console.get(timeout=0.5)
        except queue.Empty:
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

    def until(self, what, done, timeout):
        """Go on as soon as done() is true."""
        start = time.monotonic()
        while not done():
            if time.monotonic() - start > timeout:
                raise Failure(f"{what}: not seen in {timeout}s")
            self.idle(0.5)
        print(f"ok   {what} ({time.monotonic() - start:.0f}s)", flush=True)

    def run(self, what, command, expect, timeout=600, prompt=True):
        self.type(command)
        match = self.wait(what, expect, timeout)
        if prompt:
            self.wait(f"{what}: prompt", PROMPT, timeout)
        return match

# the guest waits for its address and shows it as soon as it has one
DHCP = "until ifconfig en0 | grep -q 'inet '; do sleep 1; done; ifconfig en0"
# addresses, and the keyboard, mouse and USB stick of this test by number and by name
PERSONAL = re.compile(r"(?i)\b(?:[0-9a-f]{2}:){5}[0-9a-f]{2}\b|\b0627:0001|\b46f4:0001|HARDDISK|QEMU USB|"
                      r"525400123[0-9a-f]{3}|\b192\.168\.\d+\.\d+|\b10\.0\.\d+\.\d+")
STICK_SIZE = 4 << 20
ESP_OFFSET = 1 << 20
BOARDS = {
    "bcm2710-rpi-2-b.dtb": "Raspberry Pi 2 Model B v1.2",
    "bcm2710-rpi-3-b.dtb": "Raspberry Pi 3 Model B",
    "bcm2710-rpi-3-b-plus.dtb": "Raspberry Pi 3 Model B+",
}


class Failure(Exception):
    pass


def esp(guest):
    return f"{guest.card}@@{ESP_OFFSET}"


def start_noted(guest):
    """The loader's note that a start has not reached the login window yet."""
    return subprocess.run(["mdir", "-b", "-i", esp(guest), "::/PARTIDA.TRY"], capture_output=True).returncode == 0


def check_header(guest):
    """The kernel's own lines are beside the mascot: a start that stops at them leaves the loader's."""
    width, _, pixels = guest.screen()

    def lit(left, top, right, bottom):
        return sum(max(pixels[(y * width + x) * 3:(y * width + x) * 3 + 3]) > 64
                   for y in range(top, bottom) for x in range(left, right))

    area = width - 320 - 32
    column = min(area // 2, 480)
    for line, name in enumerate(("Board", "CPU", "Memory", "Display", "SD card",
                                 "Build", "Config", "Root", "USB", "Network")):
        x = 32 + area // 2 + (line // 5 - 1) * column + 80
        y = 120 + line % 5 * 34
        if lit(x, y, x + column - 96, y + 16) < 100:  # "..." is a dozen pixels
            raise Failure(f"boot header: nothing known on the line {name}")
    if lit(width - 300, 20, width - 13, 290) < 10000:
        raise Failure("boot header: no mascot")
    print("ok   boot header complete", flush=True)
    check_pages(width, pixels)


def check_pages(width, pixels):
    """The log below is an open book: consecutive page numbers, the odd one at the left."""
    stripes = [0xFFFFFF, 0xFCEF70, 0x8ADFF9, 0x84D45A, 0xC2A6F2, 0xD64A30, 0x4668EC]

    def pixel(x, y):
        return int.from_bytes(pixels[(y * width + x) * 3:(y * width + x) * 3 + 3], "big")

    half = (width // 8 - 8 - 2) // 2
    if any(pixel((4 + half + 1) * 8, y) != 0x3C3C3C for y in range(320, 700, 20)):
        raise Failure("boot log: no line between the two halves")
    # Each page has the colour of its number; the one being written is filled.
    left, right = ((4 + start + half - 4) * 8 for start in (0, half + 2))
    colours = [pixel(x, 320) for x in (left, right)]
    if colours[0] not in stripes or colours[1] != stripes[(stripes.index(colours[0]) + 1) % 7]:
        raise Failure(f"boot log: page marks {colours} do not follow each other")
    if sum(pixel(x + 3, 323) != 0 for x in (left, right)) != 1:
        raise Failure("boot log: not one page being written")
    print("ok   boot log in two pages, left to right", flush=True)


def boot_to_shell(guest, timeout):
    guest.wait("XNU 12377 banner", re.compile(rb"Darwin Kernel Version 25\.\S+.*BCM2837"), timeout)
    guest.wait("SDHOST card", b"BCM2837SDHost: card ready", timeout)
    check_header(guest)
    guest.wait("ext4 root", re.compile(rb"BSD root: disk0s2"), timeout)
    guest.wait("launchd", b"has started up", timeout)
    guest.wait("console login", b"(console)", timeout)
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
                        re.compile(rb"\n(\d+) 1048576\s")).group(1)
    # The loader notes each start on the card, and the note goes away with the login window.
    # Restarted before that, the board would leave out its radios and its sound.
    guest.until("start finished", lambda: not start_noted(guest), timeout)
    guest.type("sudo reboot")
    guest.wait("reboot requested", b"MACH Reboot", 600)
    boot_to_shell(guest, timeout)
    read = guest.run("read back after the reboot", "cksum <$HOME/qemu.t",
                     re.compile(rb"\n(\d+) 1048576\s")).group(1)
    if read != written:
        raise Failure(f"checksum changed over the reboot: {written!r} -> {read!r}")


    if not args.no_usb:
        # The stick holds random bytes, so there is no volume to mount: read it whole.
        digest = subprocess.run(["cksum", os.path.join(guest.tmp, "stick.img")],
                                check=True, capture_output=True).stdout.split()[0]
        guest.run("USB stick", "sudo dd if=/dev/rdisk1 bs=65536 2>/dev/null | cksum",
                  re.compile(rb"\n" + digest + rb"\s"), timeout)
        # Taken out and put back while the system runs, it is a new disk.
        guest.unplug("stick0")
        guest.run("USB stick gone", "ls /dev/rdisk1", b"No such file")
        guest.monitor("blockdev-add", driver="raw", **{"node-name": "again"},
                      file={"driver": "file", "filename": os.path.join(guest.tmp, "stick.img")})
        guest.plug("usb-storage", "stick1", drive="again")
        guest.wait("USB stick's disk", re.compile(rb"usbdisk\d+ init vendor"), 300)
        guest.run("USB stick plugged in again",
                  "until [ -e /dev/rdisk1 ]; do sleep 1; done; sudo dd if=/dev/rdisk1 bs=65536 2>/dev/null | cksum",
                  re.compile(rb"\n" + digest + rb"\s"), timeout)


    # Second boot, second report. A computer reads it off the card's FAT partition, and so does this.
    report = read_report(guest, args)
    missing = [line for line in (
        "Partida OK", "Placa:    " + BOARDS[os.path.basename(args.board)], "Cartão SD OK", "Tela OK", "USB OK",
        "Som pela saída P2 PRONTO", "Programas que caíram OK",
    ) if " ".join(line.split()) not in report]
    if missing:
        # The console log says nothing about a program that crashed; the report does.
        with open(os.path.join(args.log + ".report", "SISTEMA.TXT"), encoding="utf-8", errors="replace") as file:
            details = file.read()
        details = details[max(details.find("== ls -s /Library/Logs/DiagnosticReports"), 0):]
        raise Failure(f"boot report lacks {missing}:\n{report}\n{details}")
    print("ok   boot report on the FAT partition", flush=True)
    # The report is about the board, never about its owner: nothing of what this test plugged in may be in it.
    for name in sorted(os.listdir(args.log + ".report")):
        with open(os.path.join(args.log + ".report", name), encoding="utf-8", errors="replace") as file:
            for line in file:
                if PERSONAL.search(line):
                    raise Failure(f"personal data in the report, {name}: {line.strip()[:200]}")
    print("ok   no personal data in the report", flush=True)


def read_report(guest, args, timeout=900):
    """The guest's own summary of the boot after a reboot, spaces squeezed; its files are kept beside the log."""
    kept = args.log + ".report"
    shutil.rmtree(kept, ignore_errors=True)
    os.mkdir(kept)
    deadline = time.monotonic() + timeout
    fat = esp(guest)
    while True:
        # The newest one; only a boot after another one has the log of the boot before.
        listing = subprocess.run(["mdir", "-b", "-i", fat, "::/RELATORIO"], capture_output=True, text=True).stdout
        boots = sorted(re.findall(r"BOOT\d+", listing))
        if boots:
            subprocess.run(["mcopy", "-no", "-i", fat, f"::/RELATORIO/{boots[-1]}/*", kept], capture_output=True)
        path = os.path.join(kept, "RESUMO.TXT")
        # SISTEMA.TXT is the last one written, so RESUMO.TXT is whole by then.
        if all(os.path.exists(os.path.join(kept, name)) for name in ("ANTERIOR.TXT", "SISTEMA.TXT")):
            with open(path, encoding="utf-8") as file:
                return "\n".join(" ".join(line.split()) for line in file)
        if time.monotonic() > deadline:
            raise Failure("no boot report on the FAT partition")
        guest.idle(1)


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

    def changed(before, least=100):
        now = guest.screen()[2]
        return now != before and sum(a != b for a, b in zip(before, now)) >= least

    def type_until_made(what, path):
        # Typed on the USB keyboard into Terminal, checked on the serial console.
        # Terminal may still be opening, so type again until the file is there.
        def made():
            type_usb(f"touch {path}\n")
            answer = guest.run("file asked for", f"ls -l {path}",
                               re.compile(rb"\n(-rw\S+ .*|ls: .*)" + re.escape(path.encode())), args.timeout)
            return answer.group(1).startswith(b"-rw")
        guest.until(what, made, args.timeout)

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
            guest.idle(1)
        shot(f"no-{name}")
        raise Failure(f"{what}: not drawn in {args.timeout}s")

    def differing(one, other):
        return sum(abs(a - b) > 8 for a, b in zip(one, other)) / len(one)

    boot_to_shell(guest, args.timeout)
    shot("boot")
    # The text console is black; the login window and the desktop are not.
    login = settle("login window", "login")
    # A compositor that crashes must not leave a dead picture: launchd starts it and the
    # login window again, and what follows in this test uses that second pair.
    guest.run("compositor crashed on purpose", "sudo killall -SEGV neuswc; echo status=$?", b"status=0")
    guest.wait("compositor started again", b"neuswc: drawing to", args.timeout)
    guest.wait("compositor draws again", b"neuswc: no presenter", args.timeout)
    guest.until("screen cleared", lambda: differing(guest.screen()[2][::3001], login) > 0.05, args.timeout)
    guest.run("crash report", "until ls /Library/Logs/DiagnosticReports | grep neuswc; do sleep 1; done",
              re.compile(rb"-\d{4}-\d\d-\d\d-\d+\S*\.ips"), args.timeout)
    login = settle("login window after the crash", "login")
    # On the first boot it asks for the new password twice. What is typed too early
    # is lost, so each part waits for the window to show the one before.
    def shown(before):
        """The picture once it changed and stands still; a caret is under 150 bytes."""
        guest.until("login window answered", lambda: changed(before, 150), args.timeout)
        last = guest.screen()[2]
        while True:
            guest.idle(0.5)
            now = guest.screen()[2]
            if sum(a != b for a, b in zip(last, now)) < 150:
                return now
            last = now

    first = guest.screen()[2]
    type_usb("pure")
    typed = shown(first)
    type_usb("\n")
    typed = shown(typed)
    type_usb("pure")
    shown(typed)
    type_usb("\n")
    settle("desktop", "desktop", login)
    # The session is still starting, so allow the first reports to go unseen.
    before = guest.screen()[2]

    def pointer_moves():
        for step in (-15, 15):
            for _ in range(30):
                guest.move(step, step // 2)
            if changed(before):
                return True
        return False

    guest.until("USB mouse moves the pointer", pointer_moves, args.timeout)
    type_until_made("USB keyboard reaches Terminal", "/tmp/argon.t")
    shot("terminal")
    # A tapped key must stay one letter while the compositor is too busy to pass its release on
    # (defect 33): the login window's two passwords did not match on a slow computer.
    type_usb("touch /tmp/")
    # The shell has the process number at hand, so that the compositor stops soon after the key goes down.
    guest.run("compositor to hold up", "sudo sh -c 'set -- $(ps ax | grep \"[n]euswc\"); echo armed=$?; read go; "
              "kill -STOP $1; echo asleep=$?; sleep 3; kill -CONT $1; echo awake=$?'", b"armed=0", args.timeout, prompt=False)
    guest.hold("z", True)
    guest.type("")
    guest.wait("compositor held up", b"asleep=0", args.timeout)
    guest.hold("z", False)
    guest.wait("compositor goes on", b"awake=0", args.timeout)
    type_usb("\n")
    letters = guest.run("tapped key", "sh -c 'until ls -d /tmp/z*; do sleep 1; done'",
                        re.compile(rb"/tmp/(z+)\s"), args.timeout).group(1)
    # It is really held until the compositor stops; three seconds more are about 100 letters.
    print(f"ok   letters from one key: {len(letters)}", flush=True)
    if len(letters) > 40:
        raise Failure(f"a tapped key repeated by itself: {len(letters)} letters")
    # A key that really stays down still repeats.
    type_usb("touch /tmp/")
    guest.hold("y", True)
    guest.idle(3)
    guest.hold("y", False)
    type_usb("\n")
    letters = guest.run("held key", "sh -c 'until ls -d /tmp/y*; do sleep 1; done'",
                        re.compile(rb"/tmp/(y+)\s"), args.timeout).group(1)
    print(f"ok   letters from a held key: {len(letters)}", flush=True)
    if len(letters) < 3:
        raise Failure("a held key does not repeat")
    guest.run("compositor", "ps ax", b"loginwindow")
    guest.run("sound server", "ps ax", b"coreaudiod")
    if b"BCM2837PWMAudio: engine ready" not in guest.log:
        raise Failure("the headphone jack's driver did not start")
    if args.ethernet:
        # The keyboard and the mouse, out and in again, with the desktop up.
        # Several rounds: an unplugged pair could keep channel 0 to itself (defect 30).
        pair = ("kbd", "mouse")
        for number in range(2, 7):
            guest.unplug(*pair)
            pair = (f"kbd{number}", f"mouse{number}")
            guest.plug("usb-kbd", pair[0], port="1.2")
            guest.plug("usb-mouse", pair[1], port="1.3")
        type_until_made("USB keyboard plugged in again", "/tmp/again.t")
        before = guest.screen()[2]
        guest.until("USB mouse plugged in again", pointer_moves, args.timeout)
        shot("replugged")
    if guest.lan:
        guest.run("DHCP address on en0", DHCP, b"inet 192.168.7.2 ", args.timeout)
        type_usb("ping -c 5 192.168.7.1\n")
        type_until_made("keyboard while the network runs", "/tmp/both.t")
        shot("network")
        print(f"     chip: {guest.lan.counts}", flush=True)
        if guest.lan.errors or not guest.lan.counts["ping"]:
            raise Failure(f"{args.ethernet}: {guest.lan.errors[:5] or 'no ping arrived'}")


def test_ethernet(guest, args):
    boot_to_shell(guest, args.timeout)
    guest.run("start without radios and sound", "sysctl kern.bootargs", b"kern.bootargs: pdretry=1 bt=0 audio=0")
    guest.run("DHCP address on en0", DHCP, b"inet 192.168.7.2 ", args.timeout)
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
    parser.add_argument("--timeout", type=int, default=900,
                        help="limit in seconds for each step, which ends as soon as it succeeds")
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
        if args.test == "ethernet":
            # As if the start before this one had stopped half way.
            subprocess.run(["mcopy", "-i", f"{card}@@{ESP_OFFSET}", "-", "::/PARTIDA.TRY"],
                           input=b"starting\r\n", check=True)
        # QEMU maps no PWM block: tell the audio driver to keep it in RAM.
        dtb = os.path.join(tmp, "board.dtb")
        shutil.copy(args.dtb, dtb)
        subprocess.run(["fdtput", "-t", "x", dtb, "/soc/pwm@7e20c000", "sim-only", "1"], check=True)
        args.board, args.dtb = args.dtb, dtb
        guest = Guest(args, card, tmp)
        try:
            TESTS[args.test](guest, args)
            if guest.faults():
                raise Failure(f"accesses the Cortex-A53 refuses: {guest.faults()[:5]}")
        except Failure as failure:
            print(f"FAIL {failure}")
            if guest.process.poll() is None:
                try:
                    guest.idle(3)  # the rest of a panic message
                except Failure:
                    pass
            print(ANSI.sub(b"", guest.log[-4000:]).decode("latin1"))
            print("\n".join(guest.faults()[:5]))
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
