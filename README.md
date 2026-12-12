# Prusa Pen

Turn an Original Prusa i3 MK3 into a USB pen plotter. The existing Z motors lift the pen. A spring-loaded holder takes up small changes in paper height.

**Bench status** — Marlin 2.1.3 builds for the Einsy RAMBo. The sender has been tested against a simulated serial device. Homing, travel, and pen pressure still need validation on a real MK3.

## Check USB before taking anything apart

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
- Keep the PINDA rigidly mounted and retain the unpowered bed with its steel sheet. The probe homes Z over the sheet. A nonmetallic replacement alone will not trigger it. Stop here if the probe or target is missing.
- Switch off and unplug mains and USB before changing wiring. Disconnect both heater loads at the controller and secure loose leads before using this firmware. This build has zero extruders and no heater control, thermistor inputs, print fans, filament sensing, LCD, or SD support. Never use it for printing.

## Get the firmware

Download and extract `prusa-pen-mk3` from a successful [GitHub Actions run](https://github.com/adrianseeley/prusa-pen/actions/workflows/build.yml). The archive includes `prusa-pen.hex` and both generated configuration headers.

To build locally, activate the same environment and use Git, Make, and an internet connection for the first build.

```sh
python -m pip install -r firmware/requirements.txt
make test
make firmware
```

The output is `build/prusa-pen.hex`. The build never flashes a board. [Makefile](Makefile) checks out the pinned [Marlin source](https://github.com/MarlinFirmware/Marlin/tree/1f3bcf236341b088251353026ab3757dd101e4d4). [configure.py](firmware/configure.py) checks hashes for the [matching MK3 example](https://github.com/MarlinFirmware/Configurations/tree/a586268619dcd11103ba7bba742eeed31401d131/config/examples/Prusa/MK3) and applies the plotter settings. Edit the generator to change the configuration. Rebuilding replaces the generated headers.

## First motion test

1. Confirm the board and hardware above. Remove the pen, clear the bed, and leave room for Z to rise. With the enclosure closed and printer powered, use **Configuration → Flash printer firmware** in PrusaSlicer. Select the HEX and the correct port. See [Prusa's flashing guide](https://help.prusa3d.com/article/how-to-update-firmware-mk3s-mk3s-mk3_2227). Close the flasher and check the port again.
2. Run `python pen.py probe "$PORT"`. Expect `MACHINE_TYPE:Prusa Pen` and `EXTRUDER_COUNT:0`. With the probe clear of metal, check for `z_min: open`. Repeat with a metal target under the probe and confirm `TRIGGERED`. Remove the target and check that the state clears. [Test the PINDA](https://help.prusa3d.com/article/p-i-n-d-a-superpinda-sensor-testing_2091) before homing. Stop if the readings disagree.
3. Check the example offline. The second command **moves the machine**. Stay at the power switch. Stop immediately if a motor keeps pushing against a stop or the carriage approaches the sheet without triggering. Interrupting the sender can leave moves queued.

```sh
python pen.py check examples/air-square.gcode
python pen.py send "$PORT" examples/air-square.gcode
```

The example homes all axes, raises Z to 8 mm, and traces a 20 mm square in air. The configured probe is 23 mm right and 5 mm behind the nominal tool position. It homes at sheet center. Z zero is the probe trigger height. Fit the holder so the pen can compress through homing without bottoming out. Measure contact height with your pen and paper before choosing drawing and lift heights.

## Job format

Use absolute millimeters. Include `G90` and `G28` before linear moves. The sender accepts `G0` and `G1` with X, Y, Z and positive F in mm/min, plus `G28 X Y`, `M114`, `M119` and `M400`. It strips semicolon comments and `G21`. The nominal limits are X 0–250, Y 0–210 and Z 0–210 mm. Leave clearance for the actual mount and paper clips.

The sender checks the whole file before opening USB, checks the firmware identity, waits for each `ok`, and finishes with `M400` to drain the motion queue. A timeout, reset, error, or resend request stops the stream. Check the machine before restarting a failed job.

## License

[GPL-3.0-or-later](LICENSE). Based on Marlin and its Prusa MK3 configuration by Prussia3D and Paul_GD.
