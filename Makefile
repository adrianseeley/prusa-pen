PYTHON ?= python3
MARLIN_REV := 1f3bcf236341b088251353026ab3757dd101e4d4
MARLIN_DIR := build/Marlin

.PHONY: firmware configure test
firmware: configure
	$(PYTHON) -m platformio run --project-dir $(MARLIN_DIR) -e rambo
	cp $(MARLIN_DIR)/.pio/build/rambo/firmware.hex build/prusa-pen.hex

configure:
	@test -d $(MARLIN_DIR)/.git || git clone --depth 1 --branch 2.1.3 https://github.com/MarlinFirmware/Marlin.git $(MARLIN_DIR)
	@test "$$(git -C $(MARLIN_DIR) rev-parse HEAD)" = "$(MARLIN_REV)" || { echo "Expected Marlin 2.1.3 at $(MARLIN_REV)"; exit 1; }
	@git -C $(MARLIN_DIR) apply --reverse --check -q ../../firmware/manual-z.patch || git -C $(MARLIN_DIR) apply ../../firmware/manual-z.patch
	$(PYTHON) firmware/configure.py

test:
	$(PYTHON) -m unittest discover -s tests -v
