// SPDX-License-Identifier: GPL-3.0-or-later
// Use a fresh pseudo-terminal per session. Never open a physical USB port.
#include "controller.h"
#include <assert.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <util.h>

static Controller c;
static int printer;
#define INFO "FIRMWARE_NAME:Marlin 2.1.3 MACHINE_TYPE:PrusaPen-ManualZ " \
             "KINEMATICS:Cartesian EXTRUDER_COUNT:0 UUID:test\r\n"
#define CAP "Cap:EMERGENCY_PARSER:1\r\n"
#define OK "ok P15 B3\r\n"

static void expect(const char *line) {
    char buf[128];
    size_t len = strlen(line);
    assert(len < sizeof buf);
    struct pollfd p = {.fd=printer, .events=POLLIN};
    if (!len) { assert(poll(&p, 1, 10) == 0); return; }
    size_t pos = 0;
    while (pos < len) {
        assert(poll(&p, 1, 500) == 1);
        ssize_t n = read(printer, buf+pos, len-pos);
        assert(n > 0);
        pos += n;
    }
    buf[pos] = 0;
    if (strcmp(buf,line)) fprintf(stderr, "Expected %sReceived %s",line,buf);
    assert(!strcmp(buf,line));
}

static void reply(const char *data) {
    size_t n = strlen(data);
    assert(write(printer, data, n) == (ssize_t)n);
    struct pollfd p = {.fd=c.fd, .events=POLLIN};
    assert(poll(&p, 1, 500) == 1);
    controller_poll(&c);
}

static void begin(void) {
    int slave;
    char path[256];
    assert(openpty(&printer, &slave, path, NULL, NULL) == 0);
    assert(controller_connect(&c, path));
    close(slave);
    assert(c.state == BOOT);
    assert(!controller_run(&c, HOME, 0, 0));
    expect("");
    c.deadline = 0; // Skip the startup delay.
    controller_poll(&c);
    expect("M115\n");
    assert(c.state == IDENTIFY);
}

static void finish(void) {
    controller_disconnect(&c);
    assert(c.fd == -1 && !c.identity && !c.homed && !c.referenced);
    close(printer);
}

static void connect_fake(void) {
    begin();
    reply(INFO "Cap:EMERG");
    assert(!controller_run(&c, HOME, 0, 0));
    reply("ENCY_PARSER:1\r\n" OK);
    assert(c.state == READY && !c.homed);
    assert(!controller_run(&c, JOG, 0, 1));
    assert(!controller_run(&c, SET_Z, 2, 1));
    expect("");
}

static void start_home(void) {
    assert(controller_run(&c, HOME, 0, 0));
    expect("G90\n");
    reply(OK);
    expect("G28 X Y\n");
    reply("echo:busy: processing\n");
    assert(c.state == BUSY && !c.homed && !c.referenced);
    assert(!controller_run(&c, HOME, 0, 0));
    assert(!controller_run(&c, RELEASE, 0, 0));
    expect("");
}

static void wait_position(void) {
    reply(OK);
    expect("M400\n");
    reply(OK);
    expect("M114\n");
}

static void home(void) {
    start_home();
    wait_position();
    reply("X:12.00 Y:6.00 Z:0.00 Count X:1200 Y:600 Z:0\r\n" OK);
    assert(c.state == READY && c.homed && !c.referenced);
}

static void test_identity(void) {
    begin();
    reply("FIRMWARE_NAME:Marlin 2.1.3 MACHINE_TYPE:PrusaPen EXTRUDER_COUNT:0\n" CAP OK);
    assert(c.state == FAULT && !c.identity);
    controller_stop(&c);
    expect("");
    finish();
    begin();
    reply(INFO "Cap:EMERGENCY_PARSER:0\n" OK);
    assert(c.state == FAULT && !controller_run(&c, HOME, 0, 0));
    expect("");
    finish();
}

static void test_jog(void) {
    connect_fake();
    home();
    assert(!controller_can_jog(&c, 2, 1));
    assert(!controller_run(&c, JOG, 1, -10));
    assert(!controller_run(&c, SET_Z, 2, -0.1));
    assert(!controller_run(&c, SET_Z, 2, 10.1));
    assert(controller_run(&c, SET_Z, 2, 2));
    expect("G92 Z2.000\n");
    reply(OK);
    expect("M114\n");
    reply("X:12.00 Y:6.00 Z:2.00\n" OK);
    assert(c.referenced && !controller_can_jog(&c, 2, -5));
    assert(!controller_can_jog(&c, 2, 10));

    const char *moves[] = {"G1 X12.100 F1200\n", "G1 Y5.000 F1200\n", "G1 Z0.000 F120\n"};
    const char *readings[] = {"X:12.10 Y:6 Z:2\n", "X:12.10 Y:5 Z:2\n", "X:12.10 Y:5 Z:0\n"};
    const double offsets[] = {0.1, -1, -2};
    for (int i=0; i<3; ++i) {
        assert(controller_run(&c, JOG, i, offsets[i]));
        assert(!controller_run(&c, JOG, i, offsets[i]));
        expect(moves[i]);
        wait_position();
        reply(readings[i]);
        assert(c.state == BUSY);
        reply(OK);
        assert(c.state == READY);
    }
    assert(!controller_can_jog(&c, 2, -0.1));
    assert(controller_run(&c, POSITION, 0, 0));
    expect("M114\n");
    reply("X:250.00 Y:210.00 Z:10.00\n" OK);
    for (int i=0; i<3; ++i) assert(!controller_can_jog(&c, i, 0.1));
    assert(controller_run(&c, RELEASE, 0, 0));
    expect("M84\n");
    reply(OK);
    assert(!c.homed && !c.referenced && !controller_can_jog(&c, 0, -1));
    finish();
}

static void test_stop(void) {
    for (int i=0; i<2; ++i) {
        connect_fake();
        if (i) {
            home();
            assert(controller_run(&c, JOG, 0, 5));
            expect("G1 X17.000 F1200\n");
        } else start_home();
        controller_stop(&c); // No ack from the simulated machine yet.
        expect("M112\n");
        reply(OK "Error:Printer halted\nstart\n");
        assert(c.state == HALTED && !c.homed);
        assert(!controller_run(&c, HOME, 0, 0));
        expect("");
        finish();
    }
}

static void test_faults(void) {
    const char *errors[] = {"Error:Homing Failed\n", "start\n", "Resend:1\n"};
    for (size_t i=0; i<sizeof errors/sizeof *errors; ++i) {
        connect_fake();
        start_home();
        reply(errors[i]);
        reply(OK);
        assert(c.state == FAULT && !c.homed);
        expect("");
        finish();
    }
    connect_fake();
    start_home();
    wait_position();
    reply(OK);
    assert(c.state == FAULT && !c.homed);
    finish();
    connect_fake();
    home();
    assert(controller_run(&c, JOG, 0, 5));
    expect("G1 X17.000 F1200\n");
    wait_position();
    reply("X:12 Y:6 Z:0\n" OK);
    assert(c.state == FAULT && !c.homed);
    finish();
    connect_fake();
    home();
    c.idle_limit = 0;
    controller_poll(&c);
    assert(!controller_can_jog(&c, 0, 1));
    start_home();
    c.deadline = 0;
    controller_poll(&c);
    assert(c.state == FAULT);
    controller_stop(&c);
    expect("M112\n");
    finish();
    connect_fake();
    home();
    assert(controller_run(&c, JOG, 0, 5));
    expect("G1 X17.000 F1200\n");
    close(printer);
    for (int i=0; i<50 && c.fd>=0; ++i) {
        usleep(1000);
        controller_poll(&c);
    }
    assert(c.state == OFFLINE && c.fd == -1 && !c.homed);
}

int main(void) {
    controller_init(&c);
    test_identity();
    test_jog();
    test_stop();
    test_faults();
    puts("Virtual serial tests passed (identity, homing, jogging, stop, faults and disconnect).");
}
