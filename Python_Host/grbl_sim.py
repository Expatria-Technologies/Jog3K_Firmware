"""A small grblHAL stand-in: answers the pendant's messages and moves a virtual machine.

It has no I/O of its own. Give received bytes to receive(), call advance() regularly and send
what the write callback is given. Every message is logged, so tests can look at the traffic.
"""

import math
import re
from dataclasses import dataclass, field
from typing import Optional

REALTIME = {
    0x18: "reset",
    ord("?"): "status report",
    ord("~"): "cycle start",
    ord("!"): "feed hold",
    0x80: "status report",
    0x81: "cycle start",
    0x82: "feed hold",
    0x83: "parser state report",
    0x84: "safety door",
    0x85: "jog cancel",
    0x87: "full status report",
    0x88: "optional stop toggle",
    0x89: "single block toggle",
    0x8A: "fan 0 toggle",
    0x8B: "MPG mode toggle",
    0x8C: "auto report toggle",
    0x90: "feed override 100%",
    0x91: "feed override +10%",
    0x92: "feed override -10%",
    0x93: "feed override +1%",
    0x94: "feed override -1%",
    0x95: "rapid override 100%",
    0x96: "rapid override 50%",
    0x97: "rapid override 25%",
    0x99: "spindle override 100%",
    0x9A: "spindle override +10%",
    0x9B: "spindle override -10%",
    0x9C: "spindle override +1%",
    0x9D: "spindle override -1%",
    0x9E: "spindle stop toggle",
    0xA0: "flood toggle",
    0xA1: "mist toggle",
}

STATUS_REQUESTS = (0x3F, 0x80, 0x87)
AXES = "XYZA"

IDLE, JOG, RUN, HOLD, HOME, ALARM, TOOL = "Idle", "Jog", "Run", "Hold", "Home", "Alarm", "Tool"

ERROR_BAD_COMMAND = 3
ERROR_NOT_IDLE = 8
ERROR_LOCKED = 9
ERROR_BAD_JOG = 16
ERROR_NO_FEED = 22
ERROR_NO_MACRO = 39
ERROR_ACCESS_DENIED = 78


@dataclass
class Message:
    time: float
    from_pendant: bool
    text: str
    code: Optional[int] = None  # set for real-time bytes


@dataclass
class Move:
    target: list
    feed: float


@dataclass
class GrblSim:
    write: callable = lambda data: None
    on_message: callable = lambda message: None
    max_rate: float = 20000.0
    home_time: float = 2.0
    macro_time: float = 1.0
    macro_files: set = field(default_factory=lambda: set(range(3000, 3007)))  # P<n>.macro on the SD card

    time: float = 0.0
    state: str = IDLE
    substate: int = 0
    position: list = field(default_factory=lambda: [0.0, 0.0, 0.0])
    wco: list = field(default_factory=lambda: [0.0, 0.0, 0.0])
    wcs: str = "G54"
    feed_override: int = 100
    rapid_override: int = 100
    spindle_override: int = 100
    rpm: float = 0.0
    spindle_on: bool = False
    spindle_stopped: bool = False
    flood: bool = False
    mist: bool = False
    homed: bool = False
    mpg: bool = False
    feed: float = 0.0

    # Faults
    silent: bool = False
    truncate: int = 0      # cut this many of the following reports short
    foreign_job: bool = False

    log: list = field(default_factory=list)
    problems: list = field(default_factory=list)

    _line: str = ""
    _queue: list = field(default_factory=list)
    _planned: list = None
    _busy_until: float = 0.0
    _pending_fields: set = field(default_factory=lambda: {"WCO", "Ov"})

    # ---- Messages -------------------------------------------------------------------------

    def _record(self, from_pendant, text, code=None):
        message = Message(self.time, from_pendant, text, code)
        self.log.append(message)
        self.on_message(message)

    def _problem(self, text):
        self.problems.append(text)
        self._record(True, f"PROBLEM: {text}")

    def send(self, text, eol=True):
        if not self.silent:
            self._record(False, text)
            self.write((text + ("\r\n" if eol else "")).encode("latin-1"))

    def receive(self, data):
        for c in data:
            if c in REALTIME:
                self._record(True, REALTIME[c], c)
                self._realtime(c)
            elif c >= 0x80:
                self._record(True, "unknown real-time byte", c)
                self._problem(f"unknown byte 0x{c:02X}")
            elif c in (10, 13):
                if self._line:
                    line, self._line = self._line, ""
                    self._record(True, line)
                    self._reply(self._execute(line))
            else:
                self._line += chr(c)

    def _reply(self, error):
        self.send(f"error:{error}" if error else "ok")

    # ---- Status report --------------------------------------------------------------------

    def report(self, full=False):
        fields = self._pending_fields | ({"WCO", "WCS", "Ov", "A", "MPG", "H"} if full else set())
        self._pending_fields = set()
        state = self.state
        if state == HOLD or (state == ALARM and self.substate):
            state += f":{self.substate}"
        coords = lambda values: ",".join(f"{v:.3f}" for v in values)
        text = f"<{state}|MPos:{coords(self.position)}|Bf:{100 - len(self._queue)},1023"
        running = self.spindle_on and not self.spindle_stopped
        rpm = self.rpm * self.spindle_override / 100 if running else 0
        text += f"|FS:{self.feed:.0f},{rpm:.0f}"
        if "WCO" in fields:
            text += f"|WCO:{coords(self.wco)}"
        if "WCS" in fields:
            text += f"|WCS:{self.wcs}"
        if "Ov" in fields:
            text += f"|Ov:{self.feed_override},{self.rapid_override},{self.spindle_override}"
        if "A" in fields:
            text += "|A:" + "S" * running + "F" * self.flood + "M" * self.mist
        if "MPG" in fields:
            text += f"|MPG:{int(self.mpg)}"
        if "H" in fields:
            text += f"|H:{int(self.homed)}"
        if full:
            text += "|FW:grblHAL"
        if self.truncate:
            self.truncate -= 1
            self.send(text[: len(text) // 3], eol=False)
        else:
            self.send(text + ">")

    # ---- Real-time commands ---------------------------------------------------------------

    def _realtime(self, c):
        clamp = lambda value: max(10, min(200, value))
        if c in (0x3F, 0x80, 0x87):
            self.report(full=c == 0x87)
        elif c == 0x18:
            self.reset()
        elif c == 0x85:
            if self.state == JOG:
                self._stop(IDLE)
        elif c in (0x21, 0x82):
            if self.state == JOG:
                self._stop(IDLE)
            elif self.state == RUN:
                self.state, self.substate = HOLD, 0
        elif c in (0x7E, 0x81):
            if self.state in (HOLD, TOOL):
                self.state, self.spindle_stopped = RUN, False
        elif c == 0x8B:
            self._toggle_mpg()
        elif 0x90 <= c <= 0x9E:
            step = {0: None, 1: 10, 2: -10, 3: 1, 4: -1}
            if c <= 0x94:
                change = step[c - 0x90]
                self.feed_override = 100 if change is None else clamp(self.feed_override + change)
            elif c <= 0x97:
                self.rapid_override = {0x95: 100, 0x96: 50, 0x97: 25}[c]
            elif 0x99 <= c <= 0x9D:
                change = step[c - 0x99]
                self.spindle_override = 100 if change is None else clamp(self.spindle_override + change)
            elif c == 0x9E and self.state == HOLD:
                self.spindle_stopped = not self.spindle_stopped
                self._pending_fields.add("A")
            self._pending_fields.add("Ov")
        elif c == 0xA0:
            self.flood = not self.flood
            self._pending_fields.add("A")
        elif c == 0xA1:
            self.mist = not self.mist
            self._pending_fields.add("A")

    def _toggle_mpg(self):
        # Entering is refused unless idle or in alarm, leaving is always possible.
        if self.mpg:
            self.mpg = False
        elif self.state in (IDLE, ALARM) and not self.foreign_job:
            self.mpg = True
        self._pending_fields.add("MPG")

    def reset(self):
        moving = self.state in (JOG, RUN, HOLD, HOME)
        self._stop(ALARM if moving or self.state == ALARM else IDLE)
        self.substate = 3 if moving else self.substate
        self.spindle_on = self.flood = self.mist = self.foreign_job = False
        self.feed_override = self.rapid_override = self.spindle_override = 100
        self._line = ""
        self._pending_fields |= {"WCO", "Ov"}
        self.send("GrblHAL 1.1f ['$' or '$HELP' for help]")
        if self.state == ALARM:
            self.send("[MSG:'$H'|'$X' to unlock]")

    # ---- Lines ----------------------------------------------------------------------------

    def _execute(self, line):
        line = line.upper().replace(" ", "")
        if not self.mpg:
            self._problem(f"'{line}' without control")
            return ERROR_ACCESS_DENIED
        if self.foreign_job:
            self._problem(f"'{line}' while another sender runs a job")
            return ERROR_NOT_IDLE
        if line.startswith("$J="):
            return self._jog(line[3:])
        if line == "$X":
            if self.state == ALARM:
                self.state, self.substate = IDLE, 0
                self.send("[MSG:Caution: Unlocked]")
            return 0
        if line == "$H":
            if self.state not in (IDLE, ALARM):
                return ERROR_NOT_IDLE
            self.state, self._busy_until = HOME, self.time + self.home_time
            return 0
        if self.state == ALARM:
            return ERROR_LOCKED
        if match := re.fullmatch(r"G65P(\d+)", line):
            if int(match[1]) not in self.macro_files:
                return ERROR_NO_MACRO
            self.state, self._busy_until = RUN, self.time + self.macro_time
            return 0
        if match := re.fullmatch(r"(M3|M4)?(?:S(\d+(?:\.\d*)?))?|(M5)", line):
            if match[3]:
                self.spindle_on = False
            elif match[1]:
                self.spindle_on = True
            if match[2]:
                self.rpm = float(match[2])
            self._pending_fields.add("A")
            return 0
        return ERROR_BAD_COMMAND

    def _jog(self, text):
        if self.state not in (IDLE, JOG, TOOL):
            return ERROR_NOT_IDLE
        words = re.findall(r"([A-Z])([+-]?\d*\.?\d+)", text)
        if "".join(a + b for a, b in words) != text:
            return ERROR_BAD_JOG
        relative, scale, feed, axes = False, 1.0, None, {}
        for letter, value in words:
            if letter == "G" and value in ("90", "91"):
                relative = value == "91"
            elif letter == "G" and value in ("20", "21"):
                scale = 25.4 if value == "20" else 1.0
            elif letter == "F":
                feed = float(value)
            elif letter in AXES[: len(self.position)] and letter not in axes:
                axes[letter] = float(value)
            else:
                return ERROR_BAD_JOG
        if not axes:
            return ERROR_BAD_JOG
        if not feed:
            return ERROR_NO_FEED
        target = list(self._planned or self.position)
        for letter, value in axes.items():
            i = AXES.index(letter)
            target[i] = target[i] + value * scale if relative else value * scale + self.wco[i]
        self._queue.append(Move(target, min(feed * scale, self.max_rate)))
        self._planned = target
        self.state = JOG
        return 0

    # ---- Motion ---------------------------------------------------------------------------

    def _stop(self, state):
        self._queue.clear()
        self._planned = None
        self.feed = 0.0
        self.state = state

    def advance(self, dt):
        self.time += dt
        if self.state == JOG:
            while self._queue and dt > 0:
                move = self._queue[0]
                distance = math.dist(self.position, move.target)
                step = move.feed / 60 * dt
                self.feed = move.feed
                if step >= distance:
                    self.position = list(move.target)
                    self._queue.pop(0)
                    dt -= distance / (move.feed / 60)
                else:
                    self.position = [p + (t - p) * step / distance for p, t in zip(self.position, move.target)]
                    dt = 0
            if not self._queue:
                self._stop(IDLE)
        elif self.state == HOME and self.time >= self._busy_until:
            self.position = [0.0] * len(self.position)
            self.homed = True
            self.substate = 0
            self._pending_fields.add("H")
            self._stop(IDLE)
        elif self.state == RUN and not self.foreign_job and self.time >= self._busy_until:
            self._stop(IDLE)

    # ---- Faults ---------------------------------------------------------------------------

    def alarm(self, code=1):
        self._stop(ALARM)
        self.substate = code
        self.send(f"ALARM:{code}")

    def tool_change(self):
        self._stop(TOOL)

    def start_job(self):
        """Another sender starts a job."""
        self.mpg = False
        self._pending_fields.add("MPG")
        self.foreign_job = True
        self.state = RUN

    def end_job(self):
        self.foreign_job = False
        self._stop(IDLE)
