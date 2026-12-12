import io
import os
from pathlib import Path
import unittest
from contextlib import redirect_stdout
from unittest.mock import Mock, patch

from serial import Serial

import pen


IDENTITY = b"FIRMWARE_NAME:Marlin 2.1.3 MACHINE_TYPE:PrusaPen-ManualZ KINEMATICS:Cartesian EXTRUDER_COUNT:0\r\n"
EXAMPLE = Path(__file__).resolve().parents[1] / "examples" / "air-square.gcode"


class JobTests(unittest.TestCase):
    def test_preflight(self):
        commands = pen.prepare(["; heading", "g21", "g90", "G28 X Y", "g1x1.5y2 f600 ; draw"])
        self.assertEqual(commands, ["G90", "G28 X Y", "G1X1.5Y2 F600", "M400"])

    def test_reject_invalid_jobs(self):
        for line in ("M104 S200", "M140 S55", "G1 E1", "G91", "G1 X5 M112", "G1 X1 X2",
                     "G0 X251", "G1 Y211", "G1 Z-1", "G1 F0", "G1 X1.2.3", "G1 X" + "0" * 96):
            with self.subTest(line=line), self.assertRaisesRegex(ValueError, "line 3"):
                pen.prepare(["G90", "G28 X Y", line])

    def test_no_probe_homing(self):
        for home in ("G28", "G28 Z", "G28 XYZ", "G28 X Y Z", "G28 X Y R5", "G28 X", "G28 Y"):
            with self.subTest(home=home), self.assertRaises(ValueError):
                pen.prepare(["G90", home], "2")

    def test_manual_height(self):
        job = ["G90", "G28 X Y", "G1 Z0 F120", "G1 Z2"]
        self.assertEqual(pen.prepare(job, "2"),
                         ["G90", "G28 X Y", "G92 Z2.000", "G1 Z0 F120", "G1 Z2", "M400"])
        for value in (None, "-1", "10.001", "1e1", "NaN", "1\nG28"):
            with self.subTest(height=value), self.assertRaises(ValueError):
                pen.prepare(job, value)
        for line in ("G1 Z10.1", "G1 Z-1", "G92 Z4", "G28 X Y"):
            with self.subTest(line=line), self.assertRaises(ValueError):
                pen.prepare(job + [line], "2")

    def test_xy_example_never_lifts(self):
        commands = pen.prepare(EXAMPLE.read_text().splitlines())
        self.assertEqual(commands[:2], ["G90", "G28 X Y"])
        self.assertFalse(any("Z" in code for code in commands))

    def test_missing_setup(self):
        for job in ([], ["G90", "G1 X1"], ["G28 X Y", "G1 X1"], ["G28 X Y", "G90", "G1 Z1"]):
            with self.subTest(job=job), self.assertRaises(ValueError):
                pen.prepare(job)

    def test_late_error_prevents_usb_open(self):
        with patch("sys.argv", ["pen.py", "send", "tty", "plot.gcode"]), \
             patch.object(Path, "read_text", return_value="G90\nG28 X Y\nG1 X50\nM109 S200"), \
             patch("pen.Serial") as port, self.assertRaises(ValueError):
            pen.main()
        port.assert_not_called()


class ConnectionTests(unittest.TestCase):
    def setUp(self):
        self.enterContext(redirect_stdout(io.StringIO()))

    def test_stock_probe_only_queries(self):
        port = Mock()
        port.readline.side_effect = [b"FIRMWARE_NAME:Prusa-Firmware\n", b"ok\n",
                                     b"z_min: open\n", b"ok\n"]
        pen.communicate(port)
        self.assertEqual([c.args[0] for c in port.write.call_args_list], [b"M115\n", b"M119\n"])

    def test_foreign_firmware_never_receives_job(self):
        for identity in (b"FIRMWARE_NAME:Prusa-Firmware\n",
                         IDENTITY.replace(b"PrusaPen-ManualZ", b"Prusa Pen"),
                         IDENTITY.replace(b"COUNT:0", b"COUNT:1")):
            port = Mock()
            port.readline.side_effect = [identity, b"ok\n"]
            with self.assertRaisesRegex(RuntimeError, "No job sent"):
                pen.communicate(port, ["G28 X Y"])
            port.write.assert_called_once_with(b"M115\n")

    def test_faults_never_replay_or_advance(self):
        for fault in (b"Resend: 2", b"Error:Failed", b"start", b"echo:Unknown command",
                      b"echo:Home XYZ First", b"!!", b"//action:cancel"):
            port = Mock()
            port.readline.side_effect = [IDENTITY, b"ok\n", fault + b"\n", b"ok\n"]
            with self.subTest(fault=fault), self.assertRaises(RuntimeError):
                pen.communicate(port, ["G28 X Y", "G1 X12"])
            self.assertEqual(port.write.call_count, 2)

    def test_timeout_on_missing_ack(self):
        port = Mock()
        port.readline.return_value = b"echo:busy: processing\n"
        with patch("pen.time.monotonic", side_effect=[0, 1, 9]), self.assertRaises(TimeoutError):
            pen.exchange(port, "M115", timeout=8)
        port.write.assert_called_once()

    def test_split_acknowledgement(self):
        port = Mock()
        port.readline.side_effect = [b"okay\n", b"o", b"k P15 B3\r\n"]
        self.assertEqual(pen.exchange(port, "M400"), ["okay"])

    @unittest.skipUnless(os.name == "posix", "requires a pseudo-terminal")
    def test_example_over_real_serial_interface(self):
        from concurrent.futures import ThreadPoolExecutor
        import pty
        import select

        commands = pen.prepare(EXAMPLE.read_text().splitlines())
        master, slave = pty.openpty()
        try:
            with ThreadPoolExecutor(max_workers=1) as pool, \
                 Serial(os.ttyname(slave), pen.BAUD, timeout=0.1) as port:
                task = pool.submit(pen.communicate, port, commands)
                for expected in ["M115", *commands]:
                    buf = b""
                    while b"\n" not in buf:
                        self.assertTrue(select.select([master], [], [], 2)[0], expected)
                        buf += os.read(master, 256)
                    self.assertEqual(buf, (expected + "\n").encode())
                    if expected == "M115":
                        os.write(master, IDENTITY)
                    os.write(master, b"echo:busy: processing\nok P15 B3\n")
                task.result(timeout=2)
                self.assertEqual(commands[-1], "M400")
        finally:
            os.close(slave)
            os.close(master)


if __name__ == "__main__":
    unittest.main()
