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

APP_DIR := build/PrusaPen.app
APP_CFLAGS := -std=c17 -O2 -Wall -Wextra -Werror -D_DARWIN_C_SOURCE -mmacosx-version-min=12.0
APP_LIBS := -framework AppKit -framework CoreFoundation -framework CoreGraphics -lobjc

.PHONY: app app-test
app:
	mkdir -p $(APP_DIR)/Contents/MacOS
	cp app/Info.plist $(APP_DIR)/Contents/
	$(CC) $(APP_CFLAGS) -arch arm64 -arch x86_64 app/main.c app/controller.c -o $(APP_DIR)/Contents/MacOS/PrusaPen $(APP_LIBS)
	codesign --force --sign - $(APP_DIR)
	codesign --verify --strict --all-architectures $(APP_DIR)
	ditto -c -k --keepParent $(APP_DIR) build/PrusaPen.zip

app-test:
	mkdir -p build
	$(CC) $(APP_CFLAGS) -Iapp tests/controller_test.c app/controller.c -o build/controller_test
	./build/controller_test
