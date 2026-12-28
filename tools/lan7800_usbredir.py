#!/usr/bin/env python3
# Copyright (c) 2026 dbtechnologia. SPDX-License-Identifier: NOASSERTION
"""A LAN7800 for QEMU, which models no such chip.

QEMU's usb-redir device speaks the usbredir protocol over a socket; this is
the other end of it. It answers as the Pi 3B+'s Ethernet function (0424:7800):
descriptors, vendor register requests, internal PHY, and bulk frames with the
chip's TX/RX command words. Behind the "cable" is one host, 192.168.7.1, that
answers ARP and ping and hands out 192.168.7.2 over DHCP.

A frame whose transfer is a multiple of 512 bytes and is not ended by a
zero-length packet runs into the next one, as on the real bus, and is reported.

Not modelled: real USB timing, NAKs (an idle bulk IN gets an empty packet
instead), the interrupt endpoint, filters, checksums and flow control.

    server = Lan7800(path)      # listens; QEMU connects
    qemu ... -chardev socket,id=lan,path=PATH -device usb-redir,chardev=lan,port=1
"""
import os
import socket
import struct
import sys
import threading
import time

HOST_MAC = bytes.fromhex("024c414e0001")
HOST_IP = bytes([192, 168, 7, 1])
GUEST_IP = bytes([192, 168, 7, 2])

# usbredirproto.h
HELLO, CONNECT, RESET, IFACE_INFO, EP_INFO = 0, 1, 3, 4, 5
SET_CONFIG, GET_CONFIG, CONFIG_STATUS = 6, 7, 8
SET_ALT, GET_ALT, ALT_STATUS = 9, 10, 11
START_INTR, STOP_INTR, INTR_STATUS = 15, 16, 17
CANCEL = 21
CONTROL, BULK = 100, 101
CAPS = 1 << 1 | 1 << 4 | 1 << 5     # device version, max packet size, 64-bit ids
OK, STALL = 0, 4

DEVICE = struct.pack("<BBHBBBBHHHBBBB", 18, 1, 0x0210, 255, 0, 255, 64,
                     0x0424, 0x7800, 0x0300, 0, 0, 0, 1)
CONFIG = (struct.pack("<BBHBBBBB", 9, 2, 39, 1, 1, 0, 0xE0, 1)
          + struct.pack("<BBBBBBBBB", 9, 4, 0, 0, 3, 255, 0, 255, 0)
          + struct.pack("<BBBBHB", 7, 5, 0x81, 2, 512, 0)
          + struct.pack("<BBBBHB", 7, 5, 0x02, 2, 512, 0)
          + struct.pack("<BBBBHB", 7, 5, 0x83, 3, 16, 4))

ID_REV, HW_CFG, PMT_CTL, DP_SEL, E2P_CMD, E2P_DATA = 0x000, 0x010, 0x014, 0x024, 0x040, 0x044
BURST_CAP, FCT_RX_CTL, FCT_TX_CTL = 0x090, 0x0C0, 0x0C4
MAC_RX, MAC_TX, MII_ACC, MII_DATA = 0x104, 0x108, 0x120, 0x124


def checksum(data):
    if len(data) % 2:
        data += b"\0"
    total = sum(struct.unpack(f">{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return ~total & 0xFFFF


def ipv4(proto, src, dst, payload):
    head = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), 0, 0, 64, proto, 0, src, dst)
    return head[:10] + struct.pack(">H", checksum(head)) + head[12:] + payload


class Lan7800:
    def __init__(self, path):
        self.errors = []        # things no correct driver does
        self.counts = {"tx": 0, "rx": 0, "arp": 0, "ping": 0, "dhcp": 0, "zlp": 0}
        self.longest = 0
        self.regs = {ID_REV: 0x78000002, PMT_CTL: 0x80, DP_SEL: 1 << 31, E2P_DATA: 0xFF}
        self.phy = {0: 0x1140, 1: 0x796D, 2: 0x0007, 3: 0xC132, 4: 0x01E1, 5: 0xC5E1, 10: 0x7C00}
        self.frames = []
        self.sent = b""             # bulk OUT packets of a transfer not ended yet
        self.pending = None         # what is left of the bulk IN transfer being read
        self.config = 0
        self.wide_ids = False
        self.listener = socket.socket(socket.AF_UNIX)
        self.listener.bind(path)
        self.listener.listen(1)
        threading.Thread(target=self.serve, daemon=True).start()

    # ---------------------------------------------------------- usbredir

    def serve(self):
        try:
            self.sock, _ = self.listener.accept()
            self.send(HELLO, 0, b"lan7800".ljust(64, b"\0") + struct.pack("<I", CAPS))
            while True:
                kind, length = struct.unpack("<II", self.recv(8))
                ident = struct.unpack("<Q", self.recv(8))[0] if self.wide_ids \
                    else struct.unpack("<I", self.recv(4))[0]
                self.packet(kind, ident, self.recv(length))
        except (EOFError, ConnectionError):
            pass
        except Exception as error:      # a dead thread must not look like silence
            self.errors.append(f"emulator failed: {error!r}")
            raise

    def recv(self, size):
        data = b""
        while len(data) < size:
            part = self.sock.recv(size - len(data))
            if not part:
                raise EOFError
            data += part
        return data

    def send(self, kind, ident, payload):
        self.sock.sendall(struct.pack("<IIQ" if self.wide_ids else "<III",
                                      kind, len(payload), ident) + payload)

    def describe(self):
        kinds, intervals, sizes = [255] * 32, [0] * 32, [0] * 32
        for slot, kind, interval, size in ((0, 0, 0, 64), (16, 0, 0, 64), (2, 2, 0, 512),
                                           (17, 2, 0, 512), (19, 3, 4, 16)):
            kinds[slot], intervals[slot], sizes[slot] = kind, interval, size
        self.send(IFACE_INFO, 0, struct.pack("<I", 1) + bytes(32)
                  + bytes([255]) + bytes(31) + bytes(32) + bytes([255]) + bytes(31))
        self.send(EP_INFO, 0, bytes(kinds) + bytes(intervals) + bytes(32)
                  + struct.pack("<32H", *sizes))

    def packet(self, kind, ident, data):
        if kind == HELLO:
            peer = struct.unpack("<I", data[64:68])[0] if len(data) >= 68 else 0
            self.wide_ids = bool(peer & 1 << 5)
            self.describe()
            self.send(CONNECT, 0, struct.pack("<BBBBHHH", 2, 255, 0, 255, 0x0424, 0x7800, 0x0300))
        elif kind == SET_CONFIG:
            self.config = data[0]
            self.describe()
            self.send(CONFIG_STATUS, ident, bytes([OK, self.config]))
        elif kind == GET_CONFIG:
            self.send(CONFIG_STATUS, ident, bytes([OK, self.config]))
        elif kind == SET_ALT:
            self.send(ALT_STATUS, ident, bytes([OK, data[0], data[1]]))
        elif kind == GET_ALT:
            self.send(ALT_STATUS, ident, bytes([OK, data[0], 0]))
        elif kind == START_INTR:
            self.send(INTR_STATUS, ident, bytes([OK, data[0]]))
        elif kind == CONTROL:
            self.control(ident, data)
        elif kind == BULK:
            self.bulk(ident, data)

    def control(self, ident, data):
        endpoint, request, kind, _, value, index, length = struct.unpack("<BBBBHHH", data[:10])
        body, reply, status = data[10:], b"", OK
        if kind == 0xC0 and request == 0xA1 and length == 4:
            reply = struct.pack("<I", self.read(index))
        elif kind == 0x40 and request == 0xA0 and length == 4:
            self.write(index, struct.unpack("<I", body)[0])
        elif kind == 0x80 and request == 6 and value == 0x0100:
            reply = DEVICE
        elif kind == 0x80 and request == 6 and value == 0x0200:
            reply = CONFIG
        elif kind & 0x60 == 0 and request in (0, 1, 3):
            reply = bytes(2) if kind & 0x80 else b""
        else:
            status = STALL
        reply = reply[:length]
        self.send(CONTROL, ident, struct.pack(
            "<BBBBHHH", endpoint, request, kind, status, value, index,
            len(reply) if kind & 0x80 else length) + reply)

    def bulk(self, ident, data):
        endpoint, _, length, stream = struct.unpack("<BBHI", data[:8])
        if endpoint & 0x80:
            reply = self.receive(length)
            self.send(BULK, ident, struct.pack("<BBHI", endpoint, OK, len(reply), stream) + reply)
        else:
            self.sent += data[8:]
            if (len(data) - 8) % 512 or len(data) == 8:     # a short packet ends the transfer
                self.counts["zlp"] += len(data) == 8
                whole, self.sent = self.sent, b""
                self.transmit(whole)
            self.send(BULK, ident, struct.pack("<BBHI", endpoint, OK, length, stream))

    # -------------------------------------------------------------- chip

    def read(self, reg):
        return self.regs.get(reg, 0)

    def write(self, reg, value):
        if reg == HW_CFG:
            value &= ~2                 # lite reset is done at once
        elif reg == PMT_CTL:
            value = value & ~0x10 | 0x80    # PHY reset likewise, and the chip is READY
        elif reg == DP_SEL:
            value |= 1 << 31            # data port ready
        elif reg == E2P_CMD:
            value &= ~(1 << 31)         # no EEPROM: E2P_DATA stays 0xff
        elif reg == MII_ACC and value & 1:
            phy, number = value >> 11 & 31, value >> 6 & 31
            if value & 2:
                data = self.regs.get(MII_DATA, 0) & 0xFFFF
                self.phy[number] = data & 0x7DFF if number == 0 else data
            else:
                self.regs[MII_DATA] = self.phy.get(number, 0) if phy == 1 else 0xFFFF
            value &= ~1
        elif reg == ID_REV:
            return
        self.regs[reg] = value

    def transmit(self, data):
        """One bulk OUT transfer: TX_CMD_A, TX_CMD_B, frame."""
        if len(data) < 8 + 14:
            self.errors.append(f"bulk OUT of {len(data)} bytes holds no frame")
            return
        length = struct.unpack("<I", data[:4])[0] & 0xFFFFF
        if length != len(data) - 8:
            self.errors.append(f"TX_CMD_A says {length} bytes, the transfer carries {len(data) - 8}")
            return
        if self.regs.get(MAC_TX, 0) & 1 and self.regs.get(FCT_TX_CTL, 0) >> 31:
            self.counts["tx"] += 1
            self.longest = max(self.longest, length)
            self.wire(data[8:])

    def receive(self, length):
        """The host controller asks packet by packet; a short one ends the transfer."""
        if self.pending is None:
            self.pending = self.burst()
        reply, self.pending = self.pending[:length], self.pending[length:]
        if len(reply) % 512 or not reply:
            self.pending = None
        return reply

    def burst(self):
        """One bulk IN transfer: frames, each behind its RX command words."""
        if not (self.regs.get(MAC_RX, 0) & 1 and self.regs.get(FCT_RX_CTL, 0) >> 31):
            return b""
        cap = self.regs.get(BURST_CAP, 0) * 512
        out = b""
        while self.frames:
            frame = self.frames[0].ljust(60, b"\0")
            if not self.regs[MAC_RX] & 0x10:        # FCS_STRIP
                frame += bytes(4)                   # nothing checks its value
            start = -len(out) % 4
            if len(out) + start + 10 + len(frame) > cap:
                break
            out += bytes(start) + struct.pack("<IIH", len(frame), 0, 0) + frame
            self.frames.pop(0)
            self.counts["rx"] += 1
        return out

    # --------------------------------------------------- the other host

    def wire(self, frame):
        source, kind, body = frame[6:12], frame[12:14], frame[14:]
        if kind == b"\x08\x06" and body[6:8] == b"\0\x01" and body[24:28] == HOST_IP:
            self.counts["arp"] += 1
            self.reply(source, kind, body[:6] + b"\0\x02" + HOST_MAC + HOST_IP + body[8:18])
        elif kind == b"\x08\x00":
            size, header = struct.unpack(">H", body[2:4])[0], (body[0] & 15) * 4
            payload = body[header:size]
            if body[9] == 1 and body[16:20] == HOST_IP and payload[0] == 8:
                if checksum(payload):
                    self.errors.append("ICMP payload arrived corrupted")
                    return
                self.counts["ping"] += 1
                echo = b"\0\0\0\0" + payload[4:]
                echo = echo[:2] + struct.pack(">H", checksum(echo)) + echo[4:]
                self.reply(source, kind, ipv4(1, HOST_IP, body[12:16], echo))
            elif body[9] == 17 and payload[2:4] == b"\0\x43":
                self.dhcp(source, payload[8:])

    def reply(self, target, kind, body):
        self.frames.append(target + HOST_MAC + kind + body)

    def dhcp(self, source, request):
        options, at, asked = request[240:], 0, None
        while at < len(options) and options[at] != 255:
            if options[at] == 0:
                at += 1
                continue
            if options[at] == 53:
                asked = options[at + 2]
            at += 2 + options[at + 1]
        if asked not in (1, 3):
            return
        self.counts["dhcp"] += 1
        answer = (bytes([2, 1, 6, 0]) + request[4:8] + bytes(8) + GUEST_IP + HOST_IP + bytes(4)
                  + request[28:44] + bytes(192) + b"\x63\x82\x53\x63"
                  + bytes([53, 1, 2 if asked == 1 else 5, 54, 4]) + HOST_IP
                  + bytes([51, 4, 0, 0, 14, 16, 1, 4, 255, 255, 255, 0, 3, 4]) + HOST_IP + b"\xff")
        udp = struct.pack(">HHHH", 67, 68, 8 + len(answer), 0) + answer
        self.frames.append(b"\xff" * 6 + HOST_MAC + b"\x08\x00"
                           + ipv4(17, HOST_IP, b"\xff" * 4, udp))


if __name__ == "__main__":
    if os.path.exists(sys.argv[1]):
        os.unlink(sys.argv[1])
    chip = Lan7800(sys.argv[1])
    while True:
        time.sleep(2)
        print(chip.counts, "longest", chip.longest, chip.errors, flush=True)
