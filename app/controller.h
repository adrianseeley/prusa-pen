// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { OFFLINE, BOOT, IDENTIFY, READY, BUSY, FAULT, HALTED } State;
typedef enum { NONE, HOME, JOG, SET_Z, POSITION, RELEASE } Operation;

typedef struct {
    int fd;
    State state;
    Operation op;
    bool identity, emergency_parser, homed, referenced, got_position;
    double xyz[3], target, deadline, idle_limit;
    int axis;
    char request[4][48], line[512], status[160];
    size_t current, length;
    unsigned revision;
} Controller;

void controller_init(Controller *c);
bool controller_connect(Controller *c, const char *device);
void controller_disconnect(Controller *c);
void controller_poll(Controller *c);
void controller_stop(Controller *c);
bool controller_can_jog(const Controller *c, int axis, double delta);
bool controller_run(Controller *c, Operation op, int axis, double value);
