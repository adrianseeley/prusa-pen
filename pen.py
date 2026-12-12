"""USB G-code sender for a Prusa MK3 converted to a pen plotter."""
import argparse
from pathlib import Path
import re
import sys
import time

from serial import Serial
from serial.tools.list_ports import comports


BAUD = 115200
LIMITS = {"X": 250, "Y": 210, "Z": 10}
MOVE = re.compile(r"G[01](?:\s*[XYZF](?:\d+(?:\.\d*)?|\.\d+))+")
FAULT = re.compile(
    r"^start$|^error\b|^resend\b|^rs\b|^!!|unknown command|printer halted|"
    r"homing failed|home [xyz]+ first|^//\s*action:(?:cancel|pause|disconnect)",
    re.IGNORECASE,
)


def prepare(lines, z_height=None):
    """Validate the whole plot before opening USB, which can reset an Einsy."""
    if z_height is not None:
        valid = re.fullmatch(r"[0-9]+(?:\.[0-9]{1,3})?|\.[0-9]{1,3}", z_height)
        if not valid or not 0 <= float(z_height) <= LIMITS["Z"]:
            raise ValueError("--z-height must be 0 to 10 mm with up to three decimals")
        z_height = f"{float(z_height):.3f}"
    commands = []
    absolute = homed = False
    for number, raw in enumerate(lines, 1):
        code = raw.split(";", 1)[0].strip().upper()
        if not code or code == "G21":  # This firmware is always in mm.
            continue
        problem = f"line {number}: {code}"
        if not code.isascii() or len(code) >= 96:
            raise ValueError(f"invalid or oversized command on {problem}")
        if code == "G90":
            absolute = True
        elif code == "G28 X Y":
            if homed:
                raise ValueError(f"repeated homing would reset the Z reference on {problem}")
            homed = True
            commands.append(code)
            if z_height is not None:
                commands.append(f"G92 Z{z_height}")  # Assign measured clearance without moving.
            continue
        elif code.startswith("G28"):
            raise ValueError(f"only G28 X Y is safe without a Z probe on {problem}")
        elif MOVE.fullmatch(code):
            if not (homed and absolute):
                raise ValueError(f"G28 X Y and G90 required before motion on {problem}")
            seen = set()
            for key, value in re.findall(r"([XYZF])([0-9.]+)", code):
                if key in seen:
                    raise ValueError(f"duplicate {key} on {problem}")
                seen.add(key)
                if key == "Z" and z_height is None:
                    raise ValueError(f"set --z-height to the measured starting height before {problem}")
                if key == "F":
                    if float(value) <= 0:
                        raise ValueError(f"feed must be positive on {problem}")
                elif float(value) > LIMITS[key]:
                    raise ValueError(f"outside {key} travel on {problem}")
        elif code not in ("M114", "M119", "M400"):
            raise ValueError(f"unsupported plotter command on {problem}")
        commands.append(code)
    if not commands:
        raise ValueError("empty job")
    if commands[-1] != "M400":
        commands.append("M400")  # Wait for physical completion, not just acceptance.
    return commands


def exchange(port, command, timeout=120):
    """Keep one command outstanding. Never replay an unacknowledged move."""
    print(">", command, flush=True)
    port.write((command + "\n").encode("ascii"))
    deadline = time.monotonic() + timeout
    reply = []
    pending = bytearray()
    while time.monotonic() < deadline:
        pending.extend(port.readline())
        if not pending.endswith(b"\n"):
            if len(pending) > 4096:
                raise RuntimeError("invalid serial response")
            continue
        line = pending.decode("ascii", "replace").strip()
        pending.clear()
        if not line:
            continue
        print("<", line, flush=True)
        if FAULT.search(line):
            raise RuntimeError(f"controller stopped during {command}: {line}")
        if line.split()[0] == "ok":
            return reply
        reply.append(line)
    raise TimeoutError(f"no acknowledgement for {command}. Check the machine before retrying.")


def communicate(port, commands=None):
    info = exchange(port, "M115", timeout=8)
    if commands is None:
        exchange(port, "M119", timeout=8)
        return
    if not any("MACHINE_TYPE:PrusaPen-ManualZ " in line and
               re.search(r"\bEXTRUDER_COUNT:0\b", line) for line in info):
        raise RuntimeError("expected PrusaPen-ManualZ firmware with zero extruders. No job sent.")
    for command in commands:
        exchange(port, command)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    sub.add_parser("ports", help="list serial devices without opening them")
    probe = sub.add_parser("probe", help="read firmware and endstops without moving")
    probe.add_argument("port")
    check = sub.add_parser("check", help="validate a job offline and print the commands")
    check.add_argument("file", type=Path)
    send = sub.add_parser("send", help="stream a job to a converted MK3")
    send.add_argument("port")
    send.add_argument("file", type=Path)
    for cmd in (check, send):
        cmd.add_argument("--z-height", metavar="MM",
                         help="measured pen clearance at start, required for Z moves")
    args = parser.parse_args()

    if args.action == "ports":
        for port in sorted(comports()):
            print(port.device, port.description)
        return
    commands = None
    if args.action in ("check", "send"):
        commands = prepare(args.file.read_text(encoding="utf-8-sig").splitlines(), args.z_height)
        if args.action == "check":
            print(*commands, sep="\n")
            return
    with Serial(args.port, BAUD, timeout=0.25, write_timeout=3) as port:
        time.sleep(3)  # The bootloader may run when USB opens.
        port.reset_input_buffer()
        communicate(port, commands)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError) as exc:
        sys.exit(f"prusa-pen: {exc}")
    except KeyboardInterrupt:
        sys.exit("Sending interrupted. Queued moves may still run.")
