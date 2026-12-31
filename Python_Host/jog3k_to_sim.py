#!/usr/bin/env python3
"""Connects the Jog3K pendant to the MPG port of the grblHAL simulator.

Flash the USB device build (pio run -e jog3k_device -t upload) and connect the pendant to the PC. Start the
simulator from https://github.com/Expatria-Technologies/Grblhal_Simulator with a port for the sender and one
for the pendant, then this program:

    grblHAL_sim -n -p 2300 -m 2301
    python jog3k_to_sim.py

Either side may be restarted, the connection is made again. Needs Python 3.8 or later and pyserial.
"""

import argparse
import socket
import sys
import time

from grbl_sim import REALTIME, STATUS_REQUESTS
from jog3k_test import ConnectionLost, SerialPort, find_port


class Simulator:
    """The MPG port of the simulator."""

    def __init__(self, host, port):
        self.address = host, port
        self.socket = None

    def connect(self):
        try:
            self.socket = socket.create_connection(self.address, timeout=2)
        except OSError:
            return False
        self.socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.socket.setblocking(False)
        return True

    def read(self):
        try:
            data = self.socket.recv(4096)
        except BlockingIOError:
            return b""
        if not data:
            raise ConnectionError("closed by the simulator")
        return data

    def write(self, data):
        self.socket.sendall(data)

    def close(self):
        if self.socket:
            self.socket.close()
            self.socket = None


class Monitor:
    """Prints the messages in one direction, split into lines and real-time bytes."""

    def __init__(self, arrow, from_pendant, polls):
        self.arrow = arrow
        self.from_pendant = from_pendant
        self.polls = polls
        self.line = ""

    def show(self, data):
        for c in data:
            # Only the pendant sends real-time bytes, and never within a line
            if self.from_pendant and c in REALTIME:
                if self.polls or c not in STATUS_REQUESTS:
                    self._print(f"0x{c:02X} {REALTIME[c]}")
            elif c in (10, 13):
                if self.line and (self.polls or not self.line.startswith("<")):
                    self._print(self.line)
                self.line = ""
            else:
                self.line += chr(c)

    def _print(self, text):
        print(f"{time.monotonic() - START:9.3f} {self.arrow} {text}", flush=True)


START = time.monotonic()


def status(text):
    print(f"{time.monotonic() - START:9.3f} {text}", flush=True)


def connect(pendant, simulator):
    """Waits for the simulator. What the pendant sends in the meantime is dropped."""
    if not simulator.connect():
        status("Waiting for the simulator at {}:{}. Was it started with -m {}?".format(
            *simulator.address, simulator.address[1]))
        while not simulator.connect():
            pendant.read()
            time.sleep(0.5)
    pendant.read()
    status("Connected to the simulator")


def run(pendant, simulator, polls):
    from_pendant = to_pendant = None
    while True:
        try:
            if simulator.socket is None:
                connect(pendant, simulator)
                from_pendant = Monitor("pendant >", True, polls)
                to_pendant = Monitor("        <", False, polls)

            data = pendant.read()
            if data:
                from_pendant.show(data)
                simulator.write(data)

            reply = simulator.read()
            if reply:
                to_pendant.show(reply)
                pendant.write(reply)

            if not data and not reply:
                time.sleep(0.002)

        except ConnectionLost as e:
            simulator.close()
            status(f"Pendant lost, waiting for it: {e}")
            pendant.reopen()
            status(f"Pendant found on {pendant.name}")

        except OSError as e:
            simulator.close()
            status(f"Simulator lost: {e}")


def main():
    parser = argparse.ArgumentParser(description="Connects the Jog3K pendant to the grblHAL simulator")
    parser.add_argument("--port", help="serial port of the pendant, found automatically if not given")
    parser.add_argument("--sim", default="127.0.0.1:2301", metavar="HOST:PORT",
                        help="MPG port of the simulator, default %(default)s")
    parser.add_argument("--polls", action="store_true", help="also show status requests and reports")
    args = parser.parse_args()

    host, _, port = args.sim.rpartition(":")
    if not host or not port.isdigit():
        parser.error("--sim needs a host and a port, for example 127.0.0.1:2301")

    pendant = SerialPort(args.port or find_port())
    simulator = Simulator(host, int(port))
    status(f"Pendant on {pendant.name}")
    try:
        run(pendant, simulator, args.polls)
    except KeyboardInterrupt:
        pass
    finally:
        simulator.close()
        pendant.close()


if __name__ == "__main__":
    sys.exit(main())
