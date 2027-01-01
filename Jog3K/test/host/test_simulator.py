"""Runs the firmware's message code against the grblHAL simulator, with a sender on its first connection.

    python3 test_simulator.py <virtual_pendant> <grblHAL_sim>

The data takes the same way as with a real pendant: serial port, jog3k_to_sim.py, MPG port of the simulator.
"""

import json
import os
import re
import select
import socket
import subprocess
import sys
import tempfile
import threading
import time
import tty
from pathlib import Path

BRIDGE = Path(__file__).resolve().parents[3] / "Python_Host" / "jog3k_to_sim.py"
IDLE, ALARM, HOLD, CYCLE = 5, 1, 3, 2  # machine_state_t


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait(what, condition, timeout=5):
    end = time.monotonic() + timeout
    while not (value := condition()):
        if time.monotonic() > end:
            raise AssertionError(f"timeout: {what}")
        time.sleep(0.02)
    return value


class Sender:
    """The program that normally controls the machine, on the first connection."""

    def __init__(self, port):
        self.port = port
        self.text = ""
        self.connect()

    def connect(self):
        def attempt():
            try:
                self.socket = socket.create_connection(("127.0.0.1", self.port), 1)
                return True
            except OSError:
                return False
        wait("the simulator accepts the sender", attempt)
        self.socket.setblocking(False)

    def read(self):
        try:
            self.text += self.socket.recv(65536).decode("latin-1")
        except BlockingIOError:
            pass
        return self.text

    def send(self, text):
        self.read()
        self.text = ""
        self.socket.sendall(text.encode("latin-1"))

    def command(self, line):
        self.send(line + "\n")
        reply = wait(f"reply to {line}", lambda: re.search(r"^(ok|error:\d+)", self.read(), re.M))
        assert reply[1] == "ok", f"{line}: {reply[1]}"

    def report(self):
        self.send("?")
        return wait("status report", lambda: re.search(r"<.*?>", self.read()))[0]

    def position(self):
        return [float(v) for v in re.search(r"MPos:([-\d.,]+)", self.report())[1].split(",")][:3]


class Pendant:
    """The virtual pendant. A pair of pseudo terminals stands in for its USB serial port."""

    def __init__(self, exe):
        self.pendant_side, pendant_tty = os.openpty()
        self.pc_side, pc_tty = os.openpty()
        for fd in (pendant_tty, pc_tty):
            tty.setraw(fd)
        self.ttys = pendant_tty, pc_tty  # stay open, or reading the other side fails
        self.port = os.ttyname(pc_tty)
        threading.Thread(target=self._cable, daemon=True).start()
        self.process = subprocess.Popen([exe, os.ttyname(pendant_tty)], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, text=True, bufsize=1)

    def _cable(self):
        other = {self.pendant_side: self.pc_side, self.pc_side: self.pendant_side}
        while True:
            for fd in select.select(list(other), [], [])[0]:
                os.write(other[fd], os.read(fd, 4096))

    def do(self, *actions):
        for action in actions:
            if isinstance(action, str):
                self.process.stdin.write(action + "\n")
            else:
                time.sleep(action)

    def show(self):
        self.do("show")
        return json.loads(self.process.stdout.readline())

    def expect(self, timeout=5, **values):
        try:
            wait("", lambda: values.items() <= self.show().items(), timeout)
        except AssertionError:
            raise AssertionError(f"display shows {self.show()}, expected {values}") from None

    def toggle_control(self):
        self.do("press sl1 sl2", 0.2, "release sl1 sl2")


class Test:
    def __init__(self, pendant_exe, sim_exe, directory):
        self.ports = free_port(), free_port()
        self.sim = subprocess.Popen(
            [sim_exe, "-n", "-p", str(self.ports[0]), "-m", str(self.ports[1]), "-b", os.devnull, "-s", os.devnull,
             "-e", os.path.join(directory, "EEPROM.DAT")], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)
        self.pendant = Pendant(pendant_exe)
        self.bridge = None
        self.start_bridge()

    def start_bridge(self):
        self.bridge = subprocess.Popen([sys.executable, str(BRIDGE), "--port", self.pendant.port,
                                        "--sim", f"127.0.0.1:{self.ports[1]}"], stdout=subprocess.DEVNULL)

    def close(self):
        for process in (self.bridge, self.pendant.process, self.sim):
            process.kill()
            process.wait()

    # ---- Steps, in this order ----

    def works_without_sender(self):
        self.pendant.expect(state=IDLE, control=False, timeout=10)

    def sender_connects(self):
        self.sender = Sender(self.ports[0])
        for setting in ("$110=15000", "$111=15000", "$112=5000", "$120=1000", "$121=1000", "$122=1000"):
            self.sender.command(setting)
        self.sender.command("G0 X10 Y5")
        self.pendant.expect(state=IDLE, x=10, y=5)

    def no_jog_without_control(self):
        self.pendant.do("wheel 20", 0.5)
        assert self.sender.position() == [10, 5, 0]

    def takes_control(self):
        self.sender.send("")
        self.pendant.toggle_control()
        self.pendant.expect(control=True)
        wait("the sender is told", lambda: "|MPG:1" in self.sender.read())

    def wheel_jogs(self):
        self.pendant.do(*["wheel 4", 0.05] * 10)
        wait("the wheel moves the machine", lambda: self.sender.position()[0] > 10)
        time.sleep(0.5)  # it is still idle in the pendant's last report
        self.pendant.expect(state=IDLE)
        x = self.sender.position()[0]
        assert 10 < x <= 20, f"X is {x} after 10 clicks of 1 mm from 10"
        self.pendant.expect(x=x)

    def cancel_stops_queued_steps(self):
        # 1 mm steps at 1000 mm/min take 60 ms. These come much faster, for long enough to fill grblHAL's buffers
        self.pendant.do("press sl1", "feed 2", 0.05, "release sl1", 0.5)
        x = self.sender.position()[0]
        self.pendant.do(*["wheel 4", 0.01] * 300)
        time.sleep(1)
        stopped = self.sender.position()[0]
        assert stopped > x + 20, f"moved only {stopped - x} mm"
        time.sleep(0.5)
        assert self.sender.position()[0] == stopped, "still moving 1 s after the wheel stopped"
        self.pendant.expect(state=IDLE)

        # The same while the wheel turns back without a pause. The moves that are queued must not be finished first
        self.pendant.do(*["wheel 4", 0.01] * 300)
        turned = self.sender.position()[0]
        self.pendant.do(*["wheel -4", 0.01] * 150)
        x = self.sender.position()[0]
        assert x < turned, f"still going the old way after turning back, {turned} to {x} mm"
        time.sleep(0.5)
        self.pendant.expect(state=IDLE)
        self.pendant.do("press sl1", "feed -2", 0.05, "release sl1", 0.5)

    def arrow_jogs_until_released(self):
        self.pendant.do("press up", 1, "release up")
        self.pendant.expect(state=IDLE)
        distance = self.sender.position()[1] - 5
        assert 150 < distance < 300, f"moved {distance} mm in 1 s at 15000 mm/min"

    def arrow_steps(self):
        x = self.sender.position()[0]
        self.pendant.do("press sl1", "feed 2", 0.05, "release sl1", 0.05, "press right", 0.3, "release right", 0.3)
        self.pendant.expect(state=IDLE)
        assert abs(self.sender.position()[0] - x - 1) < 0.01

    def overrides(self):
        self.pendant.do("feed 3", "spindle -3")
        self.pendant.expect(feed_over=103, spindle_over=97)
        self.pendant.do("press feedreset spindlereset", 0.1, "release feedreset spindlereset")
        self.pendant.expect(feed_over=100, spindle_over=100)

    def spindle_and_coolant(self):
        self.pendant.do("press spindle", 0.1, "release spindle", "press flood", 0.1, "release flood")
        wait("both are on", lambda: re.search(r"\|A:[^|>]*S[^|>]*F|\|A:[^|>]*F[^|>]*S", self.sender.read()))
        self.sender.send("")
        self.pendant.do("press spindle", 0.1, "release spindle", "press flood", 0.1, "release flood")
        wait("both are off", lambda: re.search(r"\|A:[|>]", self.sender.read()))

    def sender_is_locked_out(self):
        before = self.sender.position()
        self.sender.send("G0 X0 Y0\n")
        time.sleep(0.5)
        assert self.sender.position() == before

    def halt(self):
        self.pendant.do("press sl1", "feed 1", 0.05, "release sl1", 0.05, "press right", 0.5, "press halt", 0.2,
                        "release right halt")
        # The simulator does not always go into alarm like a real controller, its interrupts run in another thread
        self.sender.send("")
        self.pendant.do(0.5)
        state = self.pendant.show()["state"]
        assert state in (ALARM, IDLE), f"state {state} after a reset"
        x = self.sender.position()[0]
        time.sleep(0.2)
        assert self.sender.position()[0] == x, "still moving after a reset"
        self.pendant.do("press sl1", 0.05, "press start", 0.1, "release start", "release sl1")
        self.pendant.expect(state=IDLE)

    def releases_control(self):
        if not self.pendant.show()["control"]:
            self.pendant.toggle_control()
            self.pendant.expect(control=True)
        self.sender.send("")
        self.pendant.toggle_control()
        self.pendant.expect(control=False)
        wait("the sender is told", lambda: "|MPG:0" in self.sender.read())
        self.sender.command("G0 X0 Y0")
        wait("the sender moves the machine", lambda: self.sender.position() == [0, 0, 0])

    def pendant_during_a_job(self):
        self.sender.command("G1 X100 F1000")
        self.pendant.expect(state=CYCLE)
        self.pendant.toggle_control()
        time.sleep(0.5)
        assert not self.pendant.show()["control"], "control was granted during a job"
        self.pendant.do("press hold", 0.1, "release hold")
        self.pendant.expect(state=HOLD, substate=0)  # 1 while slowing down
        self.pendant.do("press start", 0.1, "release start")
        self.pendant.expect(state=CYCLE)
        self.pendant.expect(state=IDLE, x=100, timeout=10)

    def sender_returns(self):
        # Closed with unread data, as when the program is killed
        time.sleep(0.5)
        self.sender.socket.close()
        time.sleep(1)
        assert self.sim.poll() is None, "the simulator ended"
        self.pendant.expect(state=IDLE)
        self.sender.connect()
        self.sender.command("G0 X50")

    def pendant_returns(self):
        self.pendant.expect(state=IDLE)
        self.bridge.kill()
        self.bridge.wait()
        self.pendant.expect(state=0)
        assert self.sender.position()[0] == 50
        self.start_bridge()
        self.pendant.toggle_control()
        self.pendant.expect(state=IDLE)
        self.pendant.toggle_control()
        self.pendant.expect(control=True)

    STEPS = [works_without_sender, sender_connects, no_jog_without_control, takes_control, wheel_jogs,
             cancel_stops_queued_steps, arrow_jogs_until_released, arrow_steps, overrides, spindle_and_coolant, sender_is_locked_out, halt,
             releases_control, pendant_during_a_job, sender_returns, pendant_returns]


def main():
    with tempfile.TemporaryDirectory() as directory:
        test = Test(*sys.argv[1:3], directory)
        try:
            for step in Test.STEPS:
                print(step.__name__.replace("_", " "), "...", flush=True)
                step(test)
        except AssertionError as e:
            sys.exit(f"  FAIL: {e}")
        finally:
            test.close()
    print(f"{len(Test.STEPS)} checks passed")


if __name__ == "__main__":
    main()
