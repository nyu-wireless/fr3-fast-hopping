#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""hop_frontend.py - set up, pre-stage and trigger LO hops of the front end over UDP (receive only).

  python3 hop_frontend.py --host <front-end address> --freqs 10.0e9,10.4e9

lmxhop must be running on the front end, and the stock control daemon must be stopped (see lmx2820-hop-server/).
Every frequency must be one that you are allowed to use: the LO leaks out of the front end's ports. The set-up command J
puts the high LO on 5.65 GHz for about 0.15 s and then on 10.3 GHz (low LO: 706.25 MHz, then 800 MHz).
Only the Python standard library is needed.
"""
import argparse
import socket
import statistics
import time


class HopServer:
    """One command per datagram. The reply is "OK <spi_us> <writes>" or "ERR <message>"."""

    def __init__(self, host, port, timeout=2.0):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.settimeout(timeout)
        self.sock.connect((host, port))

    def command(self, text):
        self.sock.send(text.encode())
        reply = self.sock.recv(256).decode()
        if not reply.startswith("OK"):
            raise RuntimeError(f"{text}: {reply}")
        return reply

    def setup(self):
        return self.command("J")

    def prestage(self, hz):
        """Write the next LO into the synthesiser. The current LO does not change."""
        return self.command(f"P {hz:.1f}")

    def trigger(self):
        """The hop: one register write."""
        return self.command("R")


def main():
    ap = argparse.ArgumentParser(description="Hop the front end's LO over a list of frequencies (receive only).")
    ap.add_argument("--host", required=True, help="address of the front end")
    ap.add_argument("--port", type=int, default=37101, help="37101 for the high LO (default), 37100 for the low LO")
    ap.add_argument("--freqs", required=True, help="LO frequencies in Hz, separated by commas")
    ap.add_argument("--rounds", type=int, default=10, help="how many times to visit all of them (default 10)")
    ap.add_argument("--settle", type=float, default=0.7e-3, help="seconds to wait after a trigger (default 0.7e-3)")
    ap.add_argument("--dwell", type=float, default=5e-3, help="seconds to stay on each LO (default 5e-3)")
    ap.add_argument("--no-setup", action="store_true", help="skip J, if it was sent since lmxhop started")
    a = ap.parse_args()
    freqs = [float(f) for f in a.freqs.split(",") if f]

    fe = HopServer(a.host, a.port)
    if not a.no_setup:
        print("J:", fe.setup())
    fe.prestage(freqs[0])

    round_trip_ms = []
    for _ in range(a.rounds):
        for i in range(len(freqs)):
            t0 = time.perf_counter()
            fe.trigger()                                 # hop to freqs[i], which was pre-staged
            round_trip_ms.append((time.perf_counter() - t0) * 1e3)
            usable = t0 + a.settle                       # samples taken before this moment must be dropped
            fe.prestage(freqs[(i + 1) % len(freqs)])     # write the next LO while staying on this one
            time.sleep(max(0.0, usable + a.dwell - time.perf_counter()))  # your receiver works here

    print(f"{len(round_trip_ms)} hops, trigger round trip: median {statistics.median(round_trip_ms):.3f} ms, "
          f"max {max(round_trip_ms):.3f} ms")


if __name__ == "__main__":
    main()
