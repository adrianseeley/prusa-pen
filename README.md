# Prusa Pen

USB pen plotter firmware for a stripped Original Prusa i3 MK3 or MK3S. X and Y home with StallGuard. The two Z motors lift the pen together. There is no probe or Z endstop.

**Use the manual Z build only.** Stock firmware and older Prusa Pen builds expect a PINDA. Never home with those builds after removing the probe.

**Bench status** — Marlin 2.1.3 builds for the Einsy RAMBo. The Mac app and the command-line sender have been tested against simulated serial devices. Homing, travel, and pen pressure still need validation on a real MK3.

## Mac control panel

Build the C app on macOS 12 or later with Xcode Command Line Tools. The app uses AppKit and needs no Python environment. The tests use virtual serial ports.

```sh
make app-test app
open build/PrusaPen.app
```

The build also produces `build/PrusaPen.zip` for Apple silicon and Intel Macs. The app is ad hoc signed and has no Apple notarization.

1. Close other serial programs. Select the printer port and click **Connect**. The app checks the manual Z firmware and emergency parser without moving the machine.
2. Remove the pen for the first test. Clear the full travel path before **Home X + Y**. This moves both axes without lifting the carriage. Choose a jog distance and click an axis button once per move.
3. To jog Z, measure the gap from pen tip to paper in millimeters and click **Set Z height**. This sets the coordinate without moving either motor. Both Z motors share a driver. There is no automatic Z homing or squaring. Readouts are firmware coordinates, not sensor measurements.
4. **Release motors** clears the home and height references. After release, idle timeout or reconnect, clear the path, home X/Y again and remeasure the gap.

**Emergency stop** or **Esc** in the control window sends [M112](https://marlinfw.org/docs/gcode/M112.html) immediately, even while waiting for a move to finish. This software stop depends on USB and the controller. Keep the power switch within reach. Check that motion has stopped and reset the board before reconnecting.

## Check USB

Use a powered, idle printer and a USB data cable. Opening the serial port can reset the controller. Close any other program using the port. These commands use Python 3.12 on macOS or Linux.

```sh
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r requirements.txt
python pen.py ports
```

Compare the list with USB unplugged and connected. Set `PORT` to the device that appears. The following example uses a placeholder.

```sh
PORT=/dev/cu.usbmodem1234
python pen.py probe "$PORT"
```

`probe` asks for firmware information (`M115`) and endstop states (`M119`) at 115200 baud. It sends no movement or heating commands. Save the original firmware identification. If the stock printer stays silent, see [Prusa's USB guide](https://help.prusa3d.com/article/pronterface-and-usb-cable_2222), including the RPi port setting.

## Hardware assumptions

- Stock 24 V Einsy RAMBo, TMC2130 drivers, belts, X/Y hard stops, and both Z motors. Check that the new carriage still makes contact at the original X stops.
- Keep both Z motors in their [stock Einsy sockets](https://help.prusa3d.com/article/einsy-rambo-electronics-wiring-mk3-mk3s-mk3s_2107). They share a driver. Level the gantry mechanically. The E socket stays empty.
- Switch off and unplug mains and USB before changing wiring. Disconnect both heater loads at the controller and secure loose leads before using this firmware. This build has zero extruders and no heater control, thermistor inputs, print fans, filament sensing, LCD, or SD support. Never use it for printing.

## Get the firmware

Download and extract `prusa-pen-mk3-manual-z` from a successful [GitHub Actions run](https://github.com/adrianseeley/prusa-pen/actions/workflows/build.yml). The archive includes `prusa-pen.hex` and both generated configuration headers.

To build locally, activate the same environment and use Git, Make, and an internet connection for the first build.

```sh
python -m pip install -r firmware/requirements.txt
make test
make firmware
```

The output is `build/prusa-pen.hex`. The build never flashes a board. [Makefile](Makefile) checks out the pinned [Marlin source](https://github.com/MarlinFirmware/Marlin/tree/1f3bcf236341b088251353026ab3757dd101e4d4). [configure.py](firmware/configure.py) checks hashes for the [matching MK3 example](https://github.com/MarlinFirmware/Configurations/tree/a586268619dcd11103ba7bba742eeed31401d131/config/examples/Prusa/MK3) and applies the plotter settings. [manual-z.patch](firmware/manual-z.patch) restricts homing to X/Y and removes the automatic Z lift. Rebuilding replaces the generated headers.

## First motion test

1. Remove the pen and confirm that the entire carriage clears the bed and clips at its current height. Homing will never lift it. With the enclosure closed and printer powered, use **Configuration → Flash printer firmware** in PrusaSlicer. Select the manual Z HEX and the correct port. See [Prusa's flashing guide](https://help.prusa3d.com/article/how-to-update-firmware-mk3s-mk3s-mk3_2227). Close the flasher and check the port again.
2. Run `python pen.py probe "$PORT"`. Expect `MACHINE_TYPE:PrusaPen-ManualZ` and `EXTRUDER_COUNT:0`. Stop if they differ.
3. Check the example offline. The second command **moves X and Y**. Stay at the power switch. Stop immediately if a motor keeps pushing against a stop, anything collides, or Z moves. Interrupting the sender can leave moves queued.

```sh
python pen.py check examples/air-square.gcode
python pen.py send "$PORT" examples/air-square.gcode
```

The example homes X and Y and traces a 20 mm square in air. It leaves Z stationary.

## Manual pen height

For jobs with Z moves, start with the pen raised and measure the tip's clearance above the paper. Check the whole travel path and leave enough upward room. The machine cannot detect the surface or either Z limit.

Pass the measured clearance in millimeters to both `check` and `send` with `--z-height`. For example, if the tip is exactly 2 mm above the paper, use `--z-height 2`. After X/Y homing the sender assigns `G92 Z2.000` without turning the Z motors. Then `Z0` is paper contact and `Z2` is the original height. An overestimate can drive the pen into the bed. Recheck the clearance for every job, including after a reset or motor release.

Without the flag the sender rejects Z moves. The firmware treats the starting height as zero after each X/Y home. The 0–10 mm software limits apply relative to the assigned reference. They cannot correct an inaccurate measurement.

## Job format

Use absolute millimeters. Include `G90` and one `G28 X Y` before linear moves. Bare `G28`, Z homing and homing lifts are rejected. The sender accepts `G0` and `G1` with X, Y, Z and positive F in mm/min, plus `M114`, `M119` and `M400`. It strips semicolon comments and `G21`. The nominal limits are X 0–250, Y 0–210 and Z 0–10 mm. Leave clearance for the actual mount and paper clips.

The sender checks the whole file before opening USB, checks the firmware identity, waits for each `ok`, and finishes with `M400` to drain the motion queue. A timeout, reset, error, or resend request stops the stream. Check the machine before restarting a failed job.

## License

[GPL-3.0-or-later](LICENSE). Based on Marlin and its Prusa MK3 configuration by Prussia3D and Paul_GD.
