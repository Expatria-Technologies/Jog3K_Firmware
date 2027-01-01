# Jog3K

A CNC pendant with display, handwheel and buttons for grblHAL controllers. It speaks plain grblHAL messages over
USB serial: it asks for status with `?`, reads the reports with
[grblHAL_MessageParser](https://github.com/Expatria-Technologies/grblHAL_MessageParser), and sends `$J=` jogs and
real-time commands.

| Folder | Contents |
| --- | --- |
| `Jog3K` | Firmware for the RP2040 on controller board rev A3 |
| `Python_Host` | Test app that plays the part of a grblHAL controller, and the link to the grblHAL simulator |
| `I2C_Host_Bridge` | Old I2C bridge, not used with this firmware |

## Build

Clone with `git clone --recurse-submodules`, or run `git submodule update --init` in an existing clone. Then, in `Jog3K`:

    pio run -e jog3k_host      # USB host: plugs into the S3 mini bridge (default)
    pio run -e jog3k_device    # USB device: plugs into a PC, for the test app

Add `-t upload` to flash. The USB role is fixed when compiling. As USB host the pendant is powered by the bridge.
Without a USB connection the bottom line of the display shows how far it gets:

| Display | Meaning |
| --- | --- |
| `USB: no bridge found` | Host build. No USB serial device is connected. A PC never sees this build |
| `No reply from grblHAL` | Host build: the bridge does not answer, or its firmware does not match the pendant's. Both builds: no status reports |
| `USB: nothing from PC` | Device build. No request from the PC: check the cable, connector and port |
| `USB: setup unfinished` | Device build. The PC has seen the pendant, but setting it up failed |
| `USB ok, port not open` | Device build. Start the test app |

The host build and the S3 bridge exchange numbered packets with a checksum, and the pendant sends a packet again until the
bridge confirms it (`src/usb_packet.h`). **Flash the pendant and the bridge together** when this changes, otherwise they
do not connect.

When a packet had to be sent again, the bottom line shows for 10 seconds how many of all packets since power-up that were,
for example `Resent 3/4120`. It is green while the pendant has control.

Debug output is on GPIO 0, 115200 baud, transmit only.

If the firmware crashes, the pendant restarts and the bottom line of the display shows `Crash` until a button is pressed.
The number is the core and the address, look it up in `firmware.elf` with `arm-none-eabi-addr2line`. `Crash: hang` means that
the firmware stopped for 2 seconds.

Hold SL1 while switching on to test the LEDs: they light one by one, with their names on the display.

## Taking control

Press **SL1 and SL2 together** to take control of the machine, and again to release it. It is also released after 30 seconds
without input or motion. The controller only grants control when idle or in alarm. During a tool change the S3 bridge
gives control instead, for jogging only. It ends with the tool change. The bottom line of the display shows who has control.

Halt, hold, cycle start, coolant and overrides work without control. That includes stopping the spindle during a feed hold
with the Spindle button (real-time command `0x9E`). Jogging, home, unlock, macros, and starting or stopping the spindle
while idle need control.

## Buttons and knobs

| | Alone | With SL1 | With SL2 |
| --- | --- | --- | --- |
| Wheel | Jog the selected axis, see below | Select the axis | Jog speed, 100 mm/min per click, or step, 1 mm |
| Feed knob | Feed override, 1 % | Jog mode: fast, slow, step | Rapid override 25, 50, 100 % |
| Spindle knob | Spindle override, 1 % | Divide the jog speed and the step by 1, 10, 100, 1000 | Spindle speed, 100 RPM per click |
| Press feed knob | Feed override 100 % | | |
| Press spindle knob | Spindle override 100 % | | |
| Halt | Reset | Reset | Reset |
| Hold | Feed hold | | |
| Cycle start | Cycle start | Unlock an alarm (`$X`) | Unlock an alarm (`$X`) |
| Spindle | Start or stop (`M3`, `M5`). In feed hold: spindle stop override | | |
| Flood, Mist | On or off | | |
| Home | `$H` | Macro P3006 | Same as SL1 |
| Up, Down, Left, Right | Jog Y+, Y-, X-, X+ | Macro P3000, P3001, P3002, P3003 | Same as SL1 |
| Raise, Lower | Jog Z+, Z- | Macro P3004, P3005 | Same as SL1 |

Halt, hold and cycle start act when pressed, the other buttons when released. Arrow buttons jog while they are held, or
move one step in step mode. Jogging with the wheel stops 100 ms after the wheel does,
and at once when the wheel changes direction.
After turning the wheel with SL1 or SL2 held, it only jogs again once it has rested for a quarter of a second.

The jog mode also decides how the wheel moves the machine:

| Mode | Distance per click | Feed |
| --- | --- | --- |
| Fast | 1, 0.1, 0.01 or 0.001 mm | Follows the speed of the wheel, up to the speed on the display (15000 mm/min) |
| Slow | 1, 0.1, 0.01 or 0.001 mm | The same with a lower limit (1500 mm/min) |
| Step | The step on the display | Always 1000 mm/min. Clicks within 20 ms are sent as one move |

With 1 mm per click, 10 clicks per second or less give 1000 mm/min, 50 give 5000 and 100 give 10000. Smaller steps give
less in proportion. When the wheel turns faster than the limit allows, the machine moves at the limit and drops the
clicks it cannot follow, so it does not run on afterwards.

Step mode sends at most 8 lines ahead of the controller's `ok`, so that a jog cancel is never stuck behind a full input
buffer. Clicks the machine cannot keep up with wait in the pendant. They are dropped when its queue is full or the wheel
stops, so the machine moves less far than the wheel was turned.

Hold SL1 and turn the spindle knob to change the distance per click in any mode. The bottom line of the display shows it
for a moment.

Jogging uses millimetres, so the controller has to report in millimetres (`$13=0`).

## Macros

The macro buttons send `G65 P3000` to `G65 P3006`, which run `P3000.macro` to `P3006.macro` from the root of the controller's
SD card. A button without a file shows `Error 39`. Keep **3000 to 3099** for the pendant, other numbers are in use:

| Numbers | Used by |
| --- | --- |
| Below 100 | Built into grblHAL |
| `P200`, `P201` | ATC geometry and probe setup |
| `P390` to `P396` | ATC tool change |
| `tc.macro`, `ts.macro`, `ps.macro` | grblHAL tool change, tool select and pallet shuttle |

To run a macro that has another number, let the pendant's file call it, for example `G65 P500` in `P3000.macro`.

## Test

With a pendant flashed with the USB device build and connected to a PC (Python 3.8 or later):

    pip install -r Python_Host/requirements.txt
    python Python_Host/jog3k_test.py            # shows all messages, type help for faults to simulate
    python Python_Host/jog3k_test.py --check    # asks for each action and reports pass or fail

If the pendant's port disappears, the app says when, waits for it to return and carries on.

Without a pendant, on Linux or macOS: `make -C Jog3K/test/host`. This tests the control logic, compares wheel steps with
messages recorded from the Modulus code, tests the packets over a link with faults, and runs the same `--check` against the firmware's message code on the PC.

## Connect to the grblHAL simulator

The [grblHAL simulator](https://github.com/Expatria-Technologies/Grblhal_Simulator) runs the real grblHAL code on a PC. The
pendant is its MPG, and a sender such as gSender can be connected at the same time. This needs the USB device build:

    grblHAL_sim -n -p 2300 -m 2301 -d sd      # sender on port 2300, pendant on 2301, folder sd as SD card
    python Python_Host/jog3k_to_sim.py        # links the pendant to port 2301 and shows the messages

Connect the sender to `127.0.0.1` port 2300. The pendant also works without one. Both programs can be restarted in any order.

The simulator starts with low limits, 500 mm/min and 10 mm/s². For jogging as on a machine, send it for example `$110=15000`,
`$111=15000`, `$112=5000`, and `$120`, `$121`, `$122` `=1000`. It keeps them in `EEPROM.DAT`.

Differences from a real controller: Halt during a move stops it, but does not always cause an alarm. The S3 bridge and I2C are not
part of this test.

To test this without a pendant, on Linux or macOS: `make -C Jog3K/test/host simulator SIM=<path to grblHAL_sim>`.
