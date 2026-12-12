"""Generate an XYZ-only configuration from Marlin's pinned MK3 example."""
from hashlib import sha256
from pathlib import Path
import re
from urllib.request import urlopen


BUILD = Path(__file__).resolve().parents[1] / "build"
REF = "a586268619dcd11103ba7bba742eeed31401d131"  # Configurations 2.1.3
URL = f"https://raw.githubusercontent.com/MarlinFirmware/Configurations/{REF}/config/examples/Prusa/MK3"
DIGESTS = {
    "Configuration.h": "851acc564909698982f756fc284a6903e828c549db6aeca4f24164e8c5a594a2",
    "Configuration_adv.h": "3aad944fb8a77bacd74c2e40875ad043c058b5e6604fe9809253c2d1aefd7afd",
}

# Retain the MK3's motor directions, currents, StallGuard and probe polarity.
# Z=0 is the PINDA trigger plane. Set the pen's height mechanically.
BASIC = {
    "CUSTOM_MACHINE_NAME": '"Prusa Pen"',
    "LOWBAUD": "",  # serial port 0 at 115200
    "EXTRUDERS": "0",
    "TEMP_SENSOR_0": "0",
    "TEMP_SENSOR_BED": "0",
    "TEMP_SENSOR_PROBE": "0",  # temperature input only, keep the switch
    "DEFAULT_AXIS_STEPS_PER_UNIT": "{ 100, 100, 400 }",
    "DEFAULT_MAX_FEEDRATE": "{ 80, 80, 8 }",
    "DEFAULT_MAX_ACCELERATION": "{ 500, 500, 100 }",
    "DEFAULT_ACCELERATION": "400",
    "DEFAULT_TRAVEL_ACCELERATION": "400",
    "NO_MOTION_BEFORE_HOMING": "",
    "Z_CLEARANCE_FOR_HOMING": "5",
    "Z_AFTER_HOMING": "5",
    "Z_MIN_POS": "0",
    "X_MAX_POS": "250",
    "Y_MAX_POS": "210",
    "NOZZLE_TO_PROBE_OFFSET": "{ 23, 5, 0 }",
    "Z_SAFE_HOMING_X_POINT": "125",
    "Z_SAFE_HOMING_Y_POINT": "105",
    "HOMING_FEEDRATE_MM_M": "{ 3000, 3000, 180 }",
    "Z_PROBE_FEEDRATE_FAST": "180",
}
BASIC_OFF = """
    E0_DRIVER_TYPE PIDTEMP PIDTEMPBED FILAMENT_RUNOUT_SENSOR PROBING_HEATERS_OFF
    AUTO_BED_LEVELING_BILINEAR EVENT_GCODE_AFTER_G29 SKEW_CORRECTION
    EEPROM_SETTINGS EEPROM_CHITCHAT EEPROM_BOOT_SILENT NOZZLE_PARK_FEATURE
    PRINTJOB_TIMER_AUTOSTART PRINTCOUNTER SDSUPPORT REPRAP_DISCOUNT_SMART_CONTROLLER
    LCD_INFO_SCREEN_STYLE SPEAKER REVERSE_ENCODER_DIRECTION INDIVIDUAL_AXIS_HOMING_MENU
"""
ADVANCED = {
    "AXIS_RELATIVE_MODES": "{ false, false, false }",
    "HOMING_BUMP_DIVISOR": "{ 1, 1, 2 }",
    "E0_AUTO_FAN_PIN": "-1",
}
ADVANCED_OFF = """
    PTC_BED PTC_PROBE FAN_KICKSTART_TIME ENCODER_RATE_MULTIPLIER SET_PROGRESS_MANUALLY
    BABYSTEPPING LIN_ADVANCE ADVANCED_PAUSE_FEATURE AUTO_REPORT_TEMPERATURES
    HOST_ACTION_COMMANDS CANCEL_OBJECTS M100_FREE_MEMORY_WATCHER
"""


def upstream(name):
    path = BUILD / "mk3" / name
    if path.exists():
        data = path.read_bytes()
    else:
        with urlopen(f"{URL}/{name}", timeout=30) as response:
            data = response.read()
    if sha256(data).hexdigest() != DIGESTS[name]:
        raise ValueError(f"Unexpected contents for {name}. Check the upstream version and cache.")
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists():
        path.write_bytes(data)
    return data.decode("utf-8")


def configure(source, values, disabled):
    for key, value in {**values, **dict.fromkeys(disabled.split())}.items():
        # Two conditionals contain alternative steps/mm and probe-temperature definitions.
        pattern = rf"^([ \t]*)(?://)?#define[ \t]+{key}\b.*$"
        line = f"#define {key} {value}".rstrip() if value is not None else f"//#define {key}"
        source, count = re.subn(pattern, rf"\g<1>{line}", source, flags=re.MULTILINE)
        if count != (2 if key in ("DEFAULT_AXIS_STEPS_PER_UNIT", "TEMP_SENSOR_PROBE") else 1):
            raise ValueError(f"Unexpected definition count for {key}: {count}")
    return "// Modified for Prusa Pen (Marlin 2.1.3)\n" + source


if __name__ == "__main__":
    basic = configure(upstream("Configuration.h"), BASIC, BASIC_OFF)
    # Both fan outputs are absent. Marlin otherwise suggests swapping their pins.
    basic += "\n#define FAN0_PIN -1\n#define FAN1_PIN -1\n#define NO_MK3_FAN_PINS_WARNING\n"
    advanced = configure(upstream("Configuration_adv.h"), ADVANCED, ADVANCED_OFF)
    out = BUILD / "Marlin" / "Marlin"
    out.mkdir(parents=True, exist_ok=True)
    (out / "Configuration.h").write_text(basic, encoding="utf-8")
    (out / "Configuration_adv.h").write_text(advanced, encoding="utf-8")
