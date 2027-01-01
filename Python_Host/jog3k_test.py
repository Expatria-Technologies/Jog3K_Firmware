#!/usr/bin/env python3
"""Test app for the Jog3K pendant: plays the part of a grblHAL controller.

Flash the USB device build (pio run -e jog3k_device -t upload), connect the pendant to the PC and:

    python jog3k_test.py                    find the pendant, show its messages, accept commands
    python jog3k_test.py --check            go through all functions step by step, with pass or fail
    python jog3k_test.py --virtual <exe>    use the firmware's message code running on this PC,
                                            see Jog3K/test/host. With --check it needs no operator.

Needs Python 3.8 or later and pyserial.
"""

import argparse
import json
import os
import queue
import subprocess
import sys
import threading
import time

from grbl_sim import ALARM, HOLD, IDLE, JOG, RUN, STATUS_REQUESTS, GrblSim

RASPBERRY_PI_VID = 0x2E8A

HELP = """Commands:
  alarm [code]      go into alarm          error <code>      send an error
  tool              manual tool change     idle              back to idle
  job / endjob      another sender runs a program
  silent / answer   stop or resume all replies
  cut <n>           send the next n status reports incomplete
  msg <text>        send [MSG:text]        send <text>       send a line as it is
  wco <x> <y> <z>   change the work offset wcs <G54..G59.3>
  polls             show or hide status requests and reports
  state             show the simulated machine
  help, quit"""


class ConnectionLost(Exception):
    """The pendant's serial port failed. The pendant restarted, lost power or was unplugged."""


class SerialPort:
    def __init__(self, name):
        self.name = name
        self.port = None
        self.open()

    def open(self):
        import serial

        self.port = serial.Serial(self.name, 115200, timeout=0, write_timeout=1)

    def read(self):
        try:
            return self.port.read(4096)
        except OSError as e:  # includes serial.SerialException
            raise ConnectionLost(e) from e

    def write(self, data):
        try:
            self.port.write(data)
        except OSError as e:
            raise ConnectionLost(e) from e

    def reopen(self):
        """Waits until the pendant is back. It may have another port name then."""
        try:
            self.port.close()
        except OSError:
            pass
        while True:
            time.sleep(0.2)
            try:
                self.open()
                return
            except OSError:
                ports = pendant_ports()
                if len(ports) == 1:
                    self.name = ports[0]

    def close(self):
        self.port.close()


class VirtualPendant:
    """The firmware's message code as a PC program, connected with a pseudo terminal."""

    def __init__(self, exe):
        self.name = exe
        self.master, slave = os.openpty()
        os.set_blocking(self.master, False)
        self.process = subprocess.Popen([exe, os.ttyname(slave)], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, text=True, bufsize=1)
        self.slave = slave  # stays open, so that reads do not fail before the program has started
        self.replies = queue.Queue()
        threading.Thread(target=self._collect, daemon=True).start()

    def _collect(self):
        for line in self.process.stdout:
            self.replies.put(json.loads(line))

    def read(self):
        try:
            return os.read(self.master, 4096)
        except BlockingIOError:
            if self.process.poll() is not None:
                raise ConnectionError(f"the virtual pendant ended with code {self.process.returncode}")
            return b""

    def write(self, data):
        os.write(self.master, data)

    def do(self, action):
        self.process.stdin.write(action + "\n")

    def close(self):
        if self.process.poll() is None:
            self.do("quit")
            self.process.wait(5)


class Session:
    def __init__(self, link):
        self.link = link
        self.show_polls = False
        self.quiet = False
        self.sim = GrblSim(write=link.write, on_message=self._print)
        self.start = self.last = self.heard = time.monotonic()

    def _print(self, message):
        report = not message.from_pendant and message.text.startswith("<")
        if self.quiet or ((message.code in STATUS_REQUESTS or report) and not self.show_polls):
            return
        code = f"0x{message.code:02X} " if message.code is not None else ""
        arrow = "pendant >" if message.from_pendant else "        <"
        print(f"{time.monotonic() - self.start:9.3f} {arrow} {code}{message.text}")

    def poll(self):
        now = time.monotonic()
        self.sim.advance(now - self.last)
        self.last = now
        data = self.link.read()
        if data:
            self.heard = now
            self.sim.receive(data)
        else:
            time.sleep(0.002)

    def reconnect(self, error):
        """Reports a lost connection and waits for the pendant."""
        lost = time.monotonic()
        print(f"{lost - self.start:9.3f} CONNECTION LOST, {(lost - self.heard) * 1000:.0f} ms after the last data from "
              f"the pendant\n          {error}\n          Waiting for the pendant, Ctrl+C ends the test ...")
        self.link.reopen()
        self.last = self.heard = time.monotonic()
        print(f"{self.last - self.start:9.3f} Connected to {self.link.name} again after {self.last - lost:.1f} s")

    def run(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.poll()

    def wait(self, condition, timeout):
        end = time.monotonic() + timeout
        while not condition():
            if time.monotonic() > end:
                return False
            self.poll()
        return True


# ---- Interactive use --------------------------------------------------------------------------


def command(session, line):
    sim = session.sim
    name, _, rest = line.strip().partition(" ")
    if name == "alarm":
        sim.alarm(int(rest or 1))
    elif name == "error":
        sim.send(f"error:{int(rest)}")
    elif name == "tool":
        sim.tool_change()
    elif name == "idle":
        sim.end_job()
    elif name == "job":
        sim.start_job()
    elif name == "endjob":
        sim.end_job()
    elif name in ("silent", "answer"):
        sim.silent = name == "silent"
    elif name == "cut":
        sim.truncate = int(rest)
    elif name == "msg":
        sim.send(f"[MSG:{rest}]")
    elif name == "send":
        sim.send(rest)
    elif name == "wco":
        sim.wco = [float(v) for v in rest.split()]
        if len(sim.wco) != len(sim.position):
            sim.wco = [0.0] * len(sim.position)
            raise ValueError("give one value for each axis")
        sim._pending_fields.add("WCO")
    elif name == "wcs":
        sim.wcs = rest.upper()
        sim._pending_fields.add("WCS")
    elif name == "polls":
        session.show_polls = not session.show_polls
    elif name == "state":
        position = ", ".join(f"{p:.3f}" for p in sim.position)
        print(f"{sim.state}, position {position}, control {'pendant' if sim.mpg else 'not taken'}, overrides "
              f"{sim.feed_override}/{sim.rapid_override}/{sim.spindle_override} %")
    elif name:
        print(HELP)


def interactive(session):
    lines = queue.Queue()
    threading.Thread(target=lambda: [lines.put(line) for line in sys.stdin], daemon=True).start()
    print(HELP)
    while True:
        try:
            session.poll()
        except ConnectionLost as e:
            session.reconnect(e)
        while not lines.empty():
            line = lines.get()
            if line.strip() == "quit":
                return
            try:
                command(session, line)
            except ConnectionLost as e:
                session.reconnect(e)
            except ValueError as e:
                print(f"Not understood: {e}")


# ---- Step by step check -----------------------------------------------------------------------


class Failed(Exception):
    pass


class Check:
    """Asks the operator for each action, or lets the virtual pendant do it."""

    def __init__(self, session):
        self.session = session
        self.sim = session.sim
        self.virtual = isinstance(session.link, VirtualPendant)
        self.timeout = 3 if self.virtual else 60
        self.mark = 0

    def ask(self, text, *actions):
        """Actions are for the virtual pendant: a command, or a time to wait in seconds."""
        self.mark = len(self.sim.log)
        if not self.virtual:
            print(f"  >> {text}")
            return
        for action in actions:
            if isinstance(action, str):
                self.session.link.do(action)
            else:
                self.session.run(action)

    def received(self):
        """What the pendant sent since the last ask(), without status requests."""
        return [m for m in self.sim.log[self.mark:]
                if m.from_pendant and m.code not in STATUS_REQUESTS]

    def lines(self):
        return [m.text for m in self.received() if m.code is None]

    def count(self, code):
        return sum(m.code == code for m in self.received())

    def expect(self, what, condition, timeout=None):
        if not self.session.wait(condition, timeout or self.timeout):
            seen = ", ".join(m.text for m in self.received()[-8:]) or "nothing"
            raise Failed(f"{what} (received: {seen})")

    def expect_nothing(self, seconds, allowed=()):
        self.session.run(seconds)
        extra = [m.text for m in self.received() if m.code is None or m.code not in allowed]
        if extra:
            raise Failed(f"unexpected messages: {', '.join(extra)}")

    def display(self):
        """What the pendant shows. Only the virtual pendant can tell."""
        self.session.link.do("show")
        replies = self.session.link.replies
        if not self.session.wait(lambda: not replies.empty(), 2):
            raise Failed("the virtual pendant does not answer")
        return replies.get()

    def expect_display(self, **values):
        if not self.virtual:
            return
        self.session.run(0.3)
        shown = self.display()
        wrong = {k: shown[k] for k, v in values.items() if shown[k] != v}
        if wrong:
            raise Failed(f"display shows {wrong}, expected {values}")

    # ---- Steps, in this order ----

    def expect_polls(self, low, high, other_reports=False):
        """Counts the status requests in 2 s, optionally with a report every 100 ms that it did not ask for."""
        start = len(self.sim.log)
        for _ in range(20):
            if other_reports:
                self.sim.report()
            self.session.run(0.1)
        polls = sum(m.code == 0x3F for m in self.sim.log[start:])
        if not low <= polls <= high:
            raise Failed(f"{polls} status requests in 2 s, expected {low} to {high}")

    def connects(self):
        self.expect("the pendant asks for a full report", lambda: any(m.code == 0x87 for m in self.sim.log), 10)
        self.expect_polls(5, 8)
        self.expect_display(state=5, control=False)

    def shares_reports(self):
        # Not silent, because the S3 bridge would take that for a lost pendant.
        self.expect_polls(1, 3, other_reports=True)

    def no_jog_without_control(self):
        self.ask("Turn the wheel", "wheel 20")
        if self.virtual:
            self.expect_nothing(0.5)
        else:
            self.expect_nothing(5)

    def takes_control(self):
        self.ask("Press SL1 and SL2 together", "press sl1", 0.05, "press sl2", 0.2, "release sl1 sl2")
        self.expect("control is taken", lambda: self.sim.mpg)
        self.session.run(1.2)
        if self.count(0x8B) != 1:
            raise Failed("the control request was not sent exactly once")
        self.expect_polls(14, 21)
        self.expect_display(control=True)

    def wheel_jogs(self):
        x = self.sim.position[0]
        self.ask("Turn the wheel clockwise for a moment, then stop", *["wheel 4", 0.05] * 10)
        self.expect("a jog is received", lambda: any(t.startswith("$J=") for t in self.lines()))
        self.expect("the jog is cancelled when the wheel stops", lambda: self.received()[-1].code == 0x85)
        last_jog = max(m.time for m in self.received() if m.code is None)
        if self.received()[-1].time - last_jog > 0.25:
            raise Failed("the jog was cancelled too late")
        self.expect("the machine stops", lambda: self.sim.state == IDLE)
        if self.sim.position[0] <= x:
            raise Failed("X did not move in the positive direction")
        self.expect_display(state=5, x=round(self.sim.position[0], 3))

    def selects_axis(self):
        self.ask("Hold SL1 and turn the wheel one click clockwise, to select Y",
                 "press sl1", "wheel 4", 0.05, "release sl1")
        self.expect_display(axis=1)
        self.ask("Turn the wheel" if self.virtual else "Then turn the wheel without SL1", *["wheel 4", 0.05] * 5)
        self.expect("a Y jog is received", lambda: any(" Y" in t for t in self.lines()))
        self.expect("the machine stops", lambda: self.sim.state == IDLE)

    def arrow_jogs(self):
        y = self.sim.position[1]
        self.ask("Hold the Up arrow for two seconds, then release it", "press up", 2, "release up")
        self.expect("a jog is received", lambda: any(" Y" in t for t in self.lines()))
        self.expect("the jog is cancelled on release", lambda: self.received()[-1].code == 0x85)
        self.expect("the machine stops", lambda: self.sim.state == IDLE)
        if self.sim.position[1] - y < 50:
            raise Failed(f"only moved {self.sim.position[1] - y:.1f} mm")
        if self.virtual and not 450 < self.sim.position[1] - y < 530:
            raise Failed(f"moved {self.sim.position[1] - y:.1f} mm in 2 s at 15000 mm/min")

    def arrow_steps(self):
        self.ask("Hold SL1 and turn the feed knob until the step icon and 1.000 are shown, release SL1. "
                 "Then press the Right arrow once",
                 "press sl1", "feed 2", 0.05, "release sl1", 0.05, "press right", 0.5, "release right")
        self.expect("one 1 mm step is received", lambda: self.lines() == ["$J=G91 G21 X1.0000 F1000.0"])
        self.session.run(0.5)
        if len(self.received()) != 1:
            raise Failed("more than one message for a single step")

    def feed_override(self):
        self.ask("Turn the feed knob a few clicks clockwise", "feed 3")
        self.expect("feed override goes up", lambda: self.sim.feed_override >= 103)
        self.expect_display(feed_over=103)
        self.ask("Press the feed knob", "press feedreset", 0.1, "release feedreset")
        self.expect("feed override is reset", lambda: self.sim.feed_override == 100)

    def spindle_override(self):
        self.ask("Turn the spindle knob a few clicks counterclockwise", "spindle -3")
        self.expect("spindle override goes down", lambda: self.sim.spindle_override <= 97)
        self.ask("Press the spindle knob", "press spindlereset", 0.1, "release spindlereset")
        self.expect("spindle override is reset", lambda: self.sim.spindle_override == 100)

    def rapid_override(self):
        self.ask("Hold SL2 and turn the feed knob one click counterclockwise",
                 "press sl2", "feed -1", 0.05, "release sl2")
        self.expect("rapid override is 50 %", lambda: self.sim.rapid_override == 50)
        self.expect_display(rapid_over=50)
        self.ask("Hold SL2 and turn the feed knob one click clockwise",
                 "press sl2", "feed 1", 0.05, "release sl2")
        self.expect("rapid override is 100 %", lambda: self.sim.rapid_override == 100)

    def spindle_speed(self):
        self.ask("Hold SL2 and turn the spindle knob until 1200 is shown, release SL2. Then press Spindle",
                 "press sl2", "spindle 2", 0.05, "release sl2", 0.05, "press spindle", 0.1, "release spindle")
        self.expect("the spindle starts at 1200 RPM", lambda: self.sim.spindle_on and self.sim.rpm == 1200)
        self.ask("Press Spindle, then hold SL2 and turn the spindle knob back until 1000 is shown",
                 "press spindle", 0.1, "release spindle", "press sl2", "spindle -2", 0.05, "release sl2")
        self.expect("the spindle stops", lambda: not self.sim.spindle_on)

    def spindle(self):
        self.ask("Press Spindle", "press spindle", 0.1, "release spindle")
        self.expect("the spindle starts", lambda: self.sim.spindle_on and self.sim.rpm > 0)
        self.expect_display(rpm=1000)
        self.ask("Press Spindle again", "press spindle", 0.1, "release spindle")
        self.expect("the spindle stops", lambda: not self.sim.spindle_on)
        self.expect_display(rpm=0)

    def coolant(self):
        self.ask("Press Flood, then Mist", "press flood", 0.1, "release flood", "press mist", 0.1, "release mist")
        self.expect("both are on", lambda: self.sim.flood and self.sim.mist)
        self.ask("Press both again", "press flood", 0.1, "release flood", "press mist", 0.1, "release mist")
        self.expect("both are off", lambda: not self.sim.flood and not self.sim.mist)

    def macro(self):
        self.ask("Hold SL1 and press the Up arrow", "press sl1", 0.05, "press up", 0.1, "release up", "release sl1")
        self.expect("P3000.macro is run", lambda: self.lines() == ["G65 P3000"])
        self.expect("the macro ends", lambda: self.sim.state == IDLE)
        self.sim.macro_files.remove(3006)
        self.ask("Hold SL1 and press Home. The display shows Error 39, there is no such file",
                 "press sl1", 0.05, "press home", 0.1, "release home", "release sl1")
        self.expect("P3006.macro is asked for", lambda: self.lines() == ["G65 P3006"])
        self.session.run(0.1)
        if self.virtual and self.display()["message"] != "Error 39":
            raise Failed("the error is not shown")

    def homes(self):
        self.ask("Press Home", "press home", 0.1, "release home")
        self.expect("$H is received", lambda: self.lines() == ["$H"])
        self.expect("homing ends", lambda: self.sim.state == IDLE and self.sim.homed, 5)
        self.expect_display(homed=True, state=5, x=0, y=0, z=0)

    def work_offset(self):
        self.sim.wco, self.sim.wcs = [10.0, -20.5, 3.0], "G59.1"
        self.sim._pending_fields |= {"WCO", "WCS"}
        self.expect_display(x=-10, y=20.5, z=-3, wcs=6)
        if not self.virtual:
            self.ask("Check that the display shows X -10, Y 20.5, Z -3 and G59.1")
            self.session.run(5)
        self.sim.wco, self.sim.wcs = [0.0] * 3, "G54"
        self.sim._pending_fields |= {"WCO", "WCS"}

    def unlocks_alarm(self):
        self.sim.alarm(2)
        self.expect_display(state=1, substate=2)
        self.ask("The pendant shows an alarm. Hold SL1 and press Cycle start",
                 "press sl1", 0.05, "press start", 0.1, "release start", "release sl1")
        self.expect("$X is received", lambda: self.lines() == ["$X"])
        self.expect("the alarm is gone", lambda: self.sim.state == IDLE)

    def shows_error(self):
        self.sim.send("error:15")
        self.session.run(0.1)
        if self.virtual and self.display()["message"] != "Error 15":
            raise Failed("the error is not shown")

    def bad_reports(self):
        before = self.sim.position[:]
        self.sim.position = [1.5, 2.5, 3.5]
        self.sim.truncate = 5
        self.session.run(1.0)
        self.expect_display(state=5, x=1.5, y=2.5, z=3.5)
        self.sim.position = before

    def halt(self):
        self.ask("Hold the Right arrow in fast mode (SL1 + feed knob) and press Halt" if not self.virtual else "",
                 "press sl1", "feed 1", 0.05, "release sl1", 0.05,
                 "press right", 0.6, "press halt", 0.5, "release right halt")
        self.expect("reset is received", lambda: self.count(0x18) == 1)
        self.session.run(0.5)
        after = self.received()
        after = after[[m.code for m in after].index(0x18) + 1:]
        if after:
            raise Failed(f"{after[0].text} was sent after the reset")
        if self.sim.state != ALARM:
            raise Failed("no jog was in progress, so there was no alarm")
        self.ask("Hold SL1 and press Cycle start",
                 "press sl1", 0.05, "press start", 0.1, "release start", "release sl1")
        self.expect("the alarm is unlocked", lambda: self.sim.state == IDLE)

    def releases_control(self):
        self.ask("Press SL1 and SL2 together", "press sl1 sl2", 0.2, "release sl1 sl2")
        self.expect("control is released", lambda: not self.sim.mpg)
        self.expect_display(control=False)

    def other_job(self):
        self.sim.start_job()
        self.session.run(0.5)
        self.ask("Another sender runs a job. Turn the wheel and press an arrow and Home",
                 "wheel 20", 0.2, "press up", 0.3, "release up", "press home", 0.1, "release home")
        self.expect_nothing(0.5 if self.virtual else 8)
        self.ask("Press Hold", "press hold", 0.1, "release hold")
        self.expect("the job is held", lambda: self.sim.state == HOLD)
        self.sim.spindle_on = True
        self.session.run(0.3)
        self.ask("Press Spindle", "press spindle", 0.1, "release spindle")
        self.expect("the spindle stops during the hold", lambda: self.count(0x9E) == 1 and self.sim.spindle_stopped)
        self.sim.spindle_on = False
        self.ask("Press Cycle start", "press start", 0.1, "release start")
        self.expect("the job continues", lambda: self.sim.state == RUN)
        self.ask("Press SL1 and SL2 together", "press sl1 sl2", 0.2, "release sl1 sl2")
        self.session.run(1 if self.virtual else 8)
        if self.sim.mpg or self.received():
            raise Failed("control must not be requested while a job runs")
        self.sim.end_job()
        self.session.run(0.5)

    def control_times_out(self):
        self.ask("Press SL1 and SL2 together, then do not touch anything for 30 seconds",
                 "press sl1 sl2", 0.2, "release sl1 sl2")
        self.expect("control is taken", lambda: self.sim.mpg)
        start = time.monotonic()
        self.expect("control is released after 30 s", lambda: not self.sim.mpg, 120 if not self.virtual else 33)
        if self.virtual and time.monotonic() - start < 29:
            raise Failed("control was released too early")

    def lost_connection(self):
        self.sim.silent = True
        self.session.run(4)
        self.expect_display(state=0)
        self.ask("The pendant shows Disconnected. Press Cycle start",
                 "press start", 0.1, "release start")
        self.expect_nothing(0.5 if self.virtual else 5)
        self.sim.silent = False
        self.session.run(1.5)
        self.expect_display(state=5)

    STEPS = [connects, shares_reports, no_jog_without_control, takes_control, wheel_jogs, selects_axis, arrow_jogs,
             arrow_steps, feed_override, spindle_override, rapid_override, spindle_speed, spindle, coolant, macro, homes, work_offset,
             unlocks_alarm, shows_error, bad_reports, halt, releases_control, other_job, control_times_out,
             lost_connection]

    def run(self):
        failed = 0
        for step in self.STEPS:
            name = step.__name__.replace("_", " ")
            print(f"{name} ...", flush=True)
            problems = len(self.sim.problems)
            try:
                step(self)
                if len(self.sim.problems) > problems:
                    raise Failed(self.sim.problems[problems])
                print("  PASS")
            except Failed as e:
                failed += 1
                print(f"  FAIL: {e}")
            except ConnectionLost as e:
                failed += 1
                print("  FAIL: the connection was lost")
                self.session.reconnect(e)
        print(f"{len(self.STEPS) - failed} of {len(self.STEPS)} checks passed")
        return failed == 0


def pendant_ports():
    from serial.tools import list_ports

    return [p.device for p in list_ports.comports() if p.vid == RASPBERRY_PI_VID]


def find_port():
    from serial.tools import list_ports

    ports = pendant_ports()
    if len(ports) != 1:
        found = ", ".join(p.device for p in list_ports.comports()) or "none"
        sys.exit(f"Found {len(ports)} pendants, choose a port with --port. Serial ports: {found}")
    return ports[0]


def main():
    parser = argparse.ArgumentParser(description="Simulated grblHAL controller for testing the Jog3K pendant")
    parser.add_argument("--port", help="serial port of the pendant, found automatically if not given")
    parser.add_argument("--virtual", metavar="EXE", help="run the virtual pendant instead of using a real one")
    parser.add_argument("--check", action="store_true", help="step by step check of all functions")
    parser.add_argument("--polls", action="store_true", help="also show status requests and reports")
    parser.add_argument("--verbose", action="store_true", help="show the messages during --check")
    args = parser.parse_args()

    link = VirtualPendant(args.virtual) if args.virtual else SerialPort(args.port or find_port())
    session = Session(link)
    session.show_polls = args.polls
    session.quiet = args.check and not args.verbose
    print(f"Connected to {link.name}")
    try:
        if args.check:
            sys.exit(0 if Check(session).run() else 1)
        interactive(session)
    except KeyboardInterrupt:
        pass
    finally:
        link.close()


if __name__ == "__main__":
    main()
